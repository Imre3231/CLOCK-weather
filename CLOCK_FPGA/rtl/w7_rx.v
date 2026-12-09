`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// w7_rx -- the PIC's packets (clock_link.c):
//   time, 17 bytes: A5 5A C3 3C, flags, hour, minute, second, day, month, year,
//     weekday, lead, mdays, pdays, seq, check   (bytes 4..16 sum to 0 mod 256)
//     flags: bit 0 RUN, 1 WIDE (16:9), 2 H12, 3 MONDAY, 4 HU (Hungarian)
//   rectangle: A5 5A C3 3B, x0, y0, w, h (16 bits each, high byte first),
//     check (bytes 4..12 sum to 0), then w x h pixels as R, G, B, row by row,
//     written into the frame at y x 640 + x
// A sync restarts a packet anywhere but inside a rectangle's pixels; a packet
// with a bad sum or a field out of range is dropped. Pixels leave one a clock
// while px_ok; otherwise hold stops the input FIFO (one pixel can wait here).
// A rectangle whose bytes stop for T_ABORT clocks, not held, is given up.
// ============================================================================
module w7_rx #(
    parameter T_ABORT = 5_000_000
)(
    input  wire        clk,
    input  wire        rst,
    input  wire        bv,                      // b holds a byte
    input  wire [7:0]  b,
    // time packets
    output reg         pkt_v = 1'b0,            // pulse: the fields below are a new packet
    output reg  [4:0]  flags = 5'd0,
    output reg  [4:0]  hour = 5'd0,
    output reg  [5:0]  minute = 6'd0,
    output reg  [5:0]  second = 6'd0,
    output reg  [4:0]  day = 5'd0,
    output reg  [3:0]  month = 4'd0,
    output reg  [6:0]  year = 7'd0,
    output reg  [2:0]  weekday = 3'd0,
    output reg  [2:0]  lead = 3'd0,
    output reg  [4:0]  mdays = 5'd0,
    output reg  [4:0]  pdays = 5'd0,
    // rectangle pixels
    input  wire        px_ok,                   // the frame takes pixels now
    output wire        hold,                    // stop reading the input FIFO
    output reg         px_v = 1'b0,
    output reg  [18:0] px_a = 19'd0,
    output reg  [23:0] px_rgb = 24'd0,
    output reg         dp = 1'b0                // inside a rectangle's pixels
);

reg  [23:0] sy = 24'd0;                        // the last three bytes
reg  [95:0] f = 96'd0;                         // bytes after the sync, the first highest
reg  [3:0]  n = 4'd15;                         // bytes after the sync; 15: hunting
reg         rect = 1'b0;                       // the packet is a rectangle
reg  [7:0]  sum = 8'd0;

// ---------------------------------------------------------------- time packet fields (f: bytes 4..15)
wire [7:0]  p_fl = f[95:88], p_h = f[87:80], p_mi = f[79:72], p_s = f[71:64], p_d = f[63:56];
wire [7:0]  p_mo = f[55:48], p_y = f[47:40], p_wd = f[39:32], p_ld = f[31:24], p_md = f[23:16], p_pd = f[15:8];
wire        t_ok = (sum + b == 8'd0) && (p_h < 8'd24) && (p_mi < 8'd60) && (p_s < 8'd60) &&
                   (p_d != 8'd0) && (p_d <= p_md) && (p_mo != 8'd0) && (p_mo < 8'd13) && (p_y < 8'd100) &&
                   (p_wd < 8'd7) && (p_ld < 8'd8) && (p_md >= 8'd28) && (p_md < 8'd32) &&
                   (p_pd >= 8'd28) && (p_pd < 8'd32);

// ---------------------------------------------------------------- rectangle header (f[63:0]: bytes 4..11)
wire [15:0] r_x = f[63:48], r_y = f[47:32], r_w = f[31:16], r_h = f[15:0];
wire [16:0] r_xe = {1'b0, r_x} + {1'b0, r_w}, r_ye = {1'b0, r_y} + {1'b0, r_h};
wire        r_ok = (sum + b == 8'd0) && (r_w != 16'd0) && (r_h != 16'd0) &&
                   (r_xe <= 17'd640) && (r_ye <= 17'd480);
wire [18:0] r_a = {r_y[9:0], 9'd0} + {2'd0, r_y[9:0], 7'd0} + {9'd0, r_x[9:0]};   // y x 640 + x
wire [18:0] r_n = r_w[9:0] * r_h[8:0];

// ---------------------------------------------------------------- pixels
reg  [1:0]  ph = 2'd0;                         // byte of the pixel: R, G, B
reg  [15:0] rg = 16'd0;
reg  [18:0] a = 19'd0, ra = 19'd0;             // pixel address, its row's start
reg  [9:0]  cx = 10'd0, wl = 10'd0;            // column, last column
reg  [18:0] left = 19'd0;                      // pixels still to come
reg         pw = 1'b0;                         // a pixel waits in pw_a, pw_rgb
reg  [18:0] pw_a = 19'd0;
reg  [23:0] pw_rgb = 24'd0;
reg  [23:0] quiet = 24'd0;                     // clocks without a byte
wire        pix = bv && dp && ph == 2'd2;      // this byte completes a pixel

assign hold = pw || (dp && !px_ok);

always @(posedge clk) begin
    pkt_v <= 1'b0;
    px_v  <= 1'b0;
    if (rst) begin
        n <= 4'd15; sy <= 24'd0; dp <= 1'b0; pw <= 1'b0; quiet <= 24'd0;
    end else begin
        // a waiting pixel, or one completed now (at most one waits: hold stops the reads)
        if (pw && px_ok) begin
            px_v <= 1'b1; px_a <= pw_a; px_rgb <= pw_rgb; pw <= 1'b0;
        end else if (pix && px_ok && !pw) begin
            px_v <= 1'b1; px_a <= a; px_rgb <= {rg, b};
        end
        if (pix && !(px_ok && !pw)) begin
            pw <= 1'b1; pw_a <= a; pw_rgb <= {rg, b};
        end

        if (dp) begin
            quiet <= (bv || hold) ? 24'd0 : quiet + 1'b1;
            if (!bv && !hold && quiet == T_ABORT - 1) begin
                dp <= 1'b0; n <= 4'd15; sy <= 24'd0;    // given up
            end
            if (bv) begin
                case (ph)
                2'd0:    begin rg[15:8] <= b; ph <= 2'd1; end
                2'd1:    begin rg[7:0] <= b; ph <= 2'd2; end
                default: begin                           // the pixel is complete: on to the next
                    ph <= 2'd0;
                    if (cx == wl) begin cx <= 10'd0; a <= ra + 19'd640; ra <= ra + 19'd640; end
                    else begin cx <= cx + 1'b1; a <= a + 1'b1; end
                    left <= left - 1'b1;
                    if (left == 19'd1) dp <= 1'b0;
                end
                endcase
            end
        end else if (bv) begin
            sy <= {sy[15:0], b};
            if ({sy, b} == 32'hA55AC33C || {sy, b} == 32'hA55AC33B) begin   // sync: a packet starts
                n <= 4'd0; sum <= 8'd0; rect <= (b == 8'h3B);
            end else if (n != 4'd15) begin
                if (rect && n == 4'd8) begin           // the rectangle's check byte
                    n <= 4'd15;
                    if (r_ok) begin
                        dp <= 1'b1; ph <= 2'd0; quiet <= 24'd0; sy <= 24'd0;
                        a <= r_a; ra <= r_a; cx <= 10'd0; wl <= r_w[9:0] - 1'b1; left <= r_n;
                    end
                end else if (!rect && n == 4'd12) begin    // the time packet's check byte
                    n <= 4'd15;
                    if (t_ok) begin
                        pkt_v <= 1'b1;
                        flags <= p_fl[4:0]; hour <= p_h[4:0]; minute <= p_mi[5:0]; second <= p_s[5:0];
                        day <= p_d[4:0]; month <= p_mo[3:0]; year <= p_y[6:0]; weekday <= p_wd[2:0];
                        lead <= p_ld[2:0]; mdays <= p_md[4:0]; pdays <= p_pd[4:0];
                    end
                end else begin
                    f <= {f[87:0], b}; sum <= sum + b; n <= n + 1'b1;
                end
            end
        end
    end
end

endmodule

`default_nettype wire
