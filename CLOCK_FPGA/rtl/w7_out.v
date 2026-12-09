`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// w7_out -- scans a rectangle into the pixel pipeline and writes what comes
// out to the frame in SDRAM (word y x 640 + x, {8'h00, R, G, B}); also the
// pixels of the PIC's rectangle packets (bl_*, never while a frame is drawn).
//   scan:  one pixel a clock while fewer than 512 are scanned but unwritten
//   FIFO:  512 x {address, colour}; it cannot overflow
//   write: as gfx_wr_arb, a word at most every 3 clocks, while !WrFull
// ============================================================================
module w7_out (
    input  wire        clk,
    input  wire        go,                     // pulse: scan x0..x1, y0..y1
    input  wire        stop,                   // pulse: end the scan now
    input  wire [9:0]  x0,
    input  wire [9:0]  x1,
    input  wire [8:0]  y0,
    input  wire [8:0]  y1,
    output reg         busy = 1'b0,            // scanning
    output wire        idle,                   // not scanning, every pixel written
    // pixel pipeline
    output reg         px_v = 1'b0,
    output reg  [9:0]  px_x = 10'd0,
    output reg  [8:0]  px_y = 9'd0,
    output reg  [18:0] px_a = 19'd0,
    input  wire        pp_v,
    input  wire [18:0] pp_a,
    input  wire [23:0] pp_rgb,
    // rectangle pixels
    input  wire        bl_v,
    input  wire [18:0] bl_a,
    input  wire [23:0] bl_rgb,
    output wire        room,                   // fewer than 448 entries in use
    // SDRAM write port
    output reg         WR = 1'b0,
    output reg  [22:0] WrAddr = 23'd0,
    output reg  [31:0] WrData = 32'd0,
    input  wire        WrFull
);

// ---------------------------------------------------------------- scan
reg  [9:0]  sx = 10'd0, xa = 10'd0, xb = 10'd0;
reg  [8:0]  sy = 9'd0, yb = 9'd0;
reg  [18:0] row_a = 19'd0;                     // sy x 640
reg  [9:0]  used = 10'd0;                      // scanned, not yet written
wire        issue = busy && !used[9];
wire        pop;

always @(posedge clk) begin
    px_v <= issue;
    if (issue) begin
        px_x <= sx; px_y <= sy; px_a <= row_a + {9'd0, sx};
    end
    if (stop) busy <= 1'b0;
    else if (go) begin
        busy <= 1'b1;
        sx <= x0; xa <= x0; xb <= x1; sy <= y0; yb <= y1;
        row_a <= {1'b0, y0, 9'd0} + {3'd0, y0, 7'd0};
    end else if (issue) begin
        if (sx != xb) sx <= sx + 1'b1;
        else begin
            sx <= xa; sy <= sy + 1'b1; row_a <= row_a + 19'd640;
            if (sy == yb) busy <= 1'b0;
        end
    end
    used <= used + issue + bl_v - pop;
end

assign idle = !busy && (used == 10'd0);
assign room = (used < 10'd448);

// ---------------------------------------------------------------- FIFO
reg  [42:0] mem [0:511];
reg  [9:0]  wp = 10'd0, wp_d = 10'd0, rp = 10'd0;
reg  [42:0] q = 43'd0;
always @(posedge clk) begin
    if (pp_v) mem[wp[8:0]] <= {pp_a, pp_rgb};
    else if (bl_v) mem[wp[8:0]] <= {bl_a, bl_rgb};
    q <= mem[rp[8:0]];
end
always @(posedge clk) begin
    if (pp_v || bl_v) wp <= wp + 1'b1;
    wp_d <= wp;                                // entries the read side may use
end

// ---------------------------------------------------------------- write port
reg  [1:0]  gap = 2'd0;
assign pop = (gap == 2'd0) && !WrFull && (wp_d != rp);

always @(posedge clk) begin
    WR <= 1'b0;
    if (gap != 2'd0) gap <= gap - 1'b1;
    if (pop) begin                             // q holds entry rp: rp is a clock old
        WR <= 1'b1; WrAddr <= {4'd0, q[42:24]}; WrData <= {8'h00, q[23:0]};
        rp <= rp + 1'b1; gap <= 2'd2;
    end
end

endmodule

// ============================================================================
// w7_canvas -- the text canvas, 64K x 8: port A read/write, port B read
// ============================================================================
module w7_canvas (
    input  wire        clk,
    input  wire [15:0] a_a,
    input  wire        a_we,
    input  wire [7:0]  a_d,
    output reg  [7:0]  a_q = 8'd0,
    input  wire [15:0] b_a,
    output reg  [7:0]  b_q = 8'd0
);
reg [7:0] mem [0:65535];
always @(posedge clk) begin
    if (a_we) mem[a_a] <= a_d;
    a_q <= mem[a_a];
end
always @(posedge clk) b_q <= mem[b_a];
endmodule

`default_nettype wire
