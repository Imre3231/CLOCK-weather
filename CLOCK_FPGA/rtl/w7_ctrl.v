`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// w7_ctrl -- turns packets into frames (model/w7model.py: boot, packet, frame).
//   boot:   once the SDRAM is ready, the waiting (or SDRAM failed) screen
//   RUN=0:  stop the frame being drawn; the next packet draws a full frame
//   RUN=1:  full frame when the flags change or after RUN=0; otherwise the
//           dial and the time, and the calendar when the date changes
// A frame: hand vectors, text canvas (w7_text), then its rectangles (w7_out).
// A packet that comes during a frame waits; a newer one replaces it.
// px_ok: no frame running or waiting, so a rectangle's pixels may go out.
// ============================================================================
module w7_ctrl (
    input  wire         clk,
    input  wire         rst,
    input  wire         sd_ok,                 // SDRAM ready (held)
    // packets (w7_rx)
    input  wire         pkt_v,
    input  wire [4:0]   p_flags,
    input  wire [4:0]   p_hour,
    input  wire [5:0]   p_minute,
    input  wire [5:0]   p_second,
    input  wire [4:0]   p_day,
    input  wire [3:0]   p_month,
    input  wire [6:0]   p_year,
    input  wire [2:0]   p_weekday,
    input  wire [2:0]   p_lead,
    input  wire [4:0]   p_mdays,
    input  wire [4:0]   p_pdays,
    // the shown time and settings
    output reg          have_t = 1'b0,
    output reg  [4:0]   flags = 5'd0,
    output reg  [4:0]   hour = 5'd0,
    output reg  [5:0]   minute = 6'd0,
    output reg  [5:0]   second = 6'd0,
    output reg  [4:0]   day = 5'd1,
    output reg  [3:0]   month = 4'd1,
    output reg  [6:0]   year = 7'd0,
    output reg  [2:0]   lead = 3'd0,
    output reg  [4:0]   mdays = 5'd31,
    output reg  [4:0]   pdays = 5'd31,
    // text canvas
    output reg          tx_start = 1'b0,
    output reg          tx_cal = 1'b0,
    input  wire         tx_busy,
    // frame constants (w7_pix)
    output reg  [9:0]   cxf = 10'd336,
    output reg  [9:0]   ax = 10'd4,
    output reg  [8:0]   ay = 9'd135,
    output reg  [9:0]   bx = 10'd208,
    output reg  [9:0]   rule_x0 = 10'd0,
    output reg  [9:0]   rule_x1 = 10'd0,
    output reg  [8:0]   rule_y = 9'd0,
    output reg  [9:0]   box_x0 = 10'd0,
    output reg  [9:0]   box_x1 = 10'd0,
    output reg  [8:0]   box_y0 = 9'd0,
    output reg  [8:0]   box_y1 = 9'd0,
    output reg  [191:0] hv = 192'd0,           // hands 0..2: {dv, du, cs, sn}, hand 0 lowest
    // rectangles (w7_out)
    output reg          rc_go = 1'b0,
    output reg          rc_stop = 1'b0,
    output reg  [9:0]   rc_x0 = 10'd0,
    output reg  [9:0]   rc_x1 = 10'd0,
    output reg  [8:0]   rc_y0 = 9'd0,
    output reg  [8:0]   rc_y1 = 9'd0,
    input  wire         rc_busy,
    input  wire         out_idle,
    output wire         frame_busy,            // a frame is being made
    output wire         px_ok                  // rectangle pixels may be written
);

localparam [8:0] BY = 9'd394;

// ---------------------------------------------------------------- the packet waiting
reg         pend = 1'b0;
reg  [4:0]  q_flags = 5'd0;
reg  [4:0]  q_hour = 5'd0, q_day = 5'd0, q_mdays = 5'd0, q_pdays = 5'd0;
reg  [5:0]  q_minute = 6'd0, q_second = 6'd0;
reg  [3:0]  q_month = 4'd0;
reg  [6:0]  q_year = 7'd0;
reg  [2:0]  q_weekday = 3'd0, q_lead = 3'd0;
reg  [2:0]  weekday = 3'd0;
reg         need_full = 1'b1;
reg         stop_req = 1'b0;                   // RUN=0 during a frame

wire        q_full = need_full || !have_t || (q_flags[4:1] != flags[4:1]);
wire        q_cal  = q_full || (q_day != day) || (q_month != month) || (q_year != year) ||
                     (q_weekday != weekday) || (q_lead != lead) || (q_mdays != mdays) || (q_pdays != pdays);
wire        q_same = (q_hour == hour) && (q_minute == minute) && (q_second == second);

// ---------------------------------------------------------------- layout of the shown settings
wire        wide = flags[1];
reg  [5:0]  cn = 6'd0;                                       // today's cell, 0..37
reg  [2:0]  crow = 3'd0, ccol = 3'd0;                        // its row and column
wire [5:0]  c7r = {crow, 3'd0} - {3'd0, crow};               // 7 x row
always @(posedge clk) begin
    cn <= {3'd0, lead} + {1'd0, day} - 6'd1;
    if      (cn >= 6'd35) crow <= 3'd5;
    else if (cn >= 6'd28) crow <= 3'd4;
    else if (cn >= 6'd21) crow <= 3'd3;
    else if (cn >= 6'd14) crow <= 3'd2;
    else if (cn >= 6'd7)  crow <= 3'd1;
    else                  crow <= 3'd0;
end
always @(posedge clk) ccol <= cn - c7r;                      // a clock after crow
wire [4:0]  pitch = wide ? 5'd21 : 5'd20;
wire [4:0]  rowp  = wide ? 5'd22 : 5'd19;
wire [9:0]  bxl = (wide ? 10'd21 : 10'd6) + ccol * pitch;    // ax + c0 + col x pitch
wire [8:0]  byt = (wide ? 9'd173 : 9'd179) + crow * rowp;    // ay + top0 + row x rowp

always @(posedge clk) begin                                  // settled long before the first pixel
    cxf     <= wide ? 10'd320 : 10'd336;
    ax      <= wide ? 10'd18 : 10'd4;
    ay      <= wide ? 9'd123 : 9'd135;
    bx      <= wide ? 10'd192 : 10'd208;
    rule_x0 <= wide ? 10'd22 : 10'd7;
    rule_x1 <= wide ? 10'd167 : 10'd145;
    rule_y  <= wide ? 9'd170 : 9'd176;
    box_x0  <= bxl;
    box_x1  <= bxl + pitch - 1'b1;
    box_y0  <= byt;
    box_y1  <= byt + rowp - 2'd2;
end

// ---------------------------------------------------------------- hand vectors (model: hand_vectors)
reg  [11:0] am = 12'd0;                                      // minute x 60 + second
reg  [15:0] a_h = 16'd0, a_m = 16'd0, a_s = 16'd0;           // hour, minute, second hand angles
wire [3:0]  h12 = (hour >= 5'd12) ? hour - 5'd12 : hour[3:0];
always @(posedge clk) begin
    am  <= minute * 6'd60 + second;
    a_h <= h12 * 12'd3600 + am;
    a_m <= {am, 3'd0} + {1'b0, am, 2'd0};                    // 12 am
    a_s <= second * 10'd720;
end

reg  [1:0]  hi = 2'd0;                                       // hand being set up
reg  [15:0] ang = 16'd0;
reg  [28:0] am_p = 29'd0;
reg  [11:0] idx = 12'd0;
reg  [9:0]  sin_a = 10'd0;
wire [15:0] sin_q;
reg  [1:0]  fx = 2'd0, fx2 = 2'd0;                           // {negate, quarter top} of the reads
reg  signed [15:0] sn = 16'sd0, cs = 16'sd0;
reg  signed [24:0] p1 = 0, p2 = 0, p3 = 0, p4 = 0;
wire signed [24:0] du_s = p1 - p2, dv_s = p3 + p4;
wire [15:0] du = {{6{du_s[24]}}, du_s[24:15]};                // (SH_OX sn - SH_OY cs) >> 15
wire [15:0] dv = {{6{dv_s[24]}}, dv_s[24:15]};                // (SH_OX cs + SH_OY sn) >> 15
w7_sin_rom sin_u (.clk(clk), .a(sin_a), .q(sin_q));

// sin_rom(i) as the model: the quarter wave, mirrored and negated
wire [9:0]  j0 = idx[9:0];
wire [11:0] idx_c = idx + 12'd1024;
wire signed [15:0] sv = fx2[0] ? 16'sd32767 : $signed(sin_q);
wire signed [15:0] sin_v = fx2[1] ? -sv : sv;

// ---------------------------------------------------------------- the frame sequence
localparam [3:0] F_IDLE = 4'd0, F_ANG = 4'd1, F_H0 = 4'd2, F_H1 = 4'd3, F_H2 = 4'd4, F_H3 = 4'd5,
                 F_H4 = 4'd6, F_H5 = 4'd7, F_H6 = 4'd8, F_TXT = 4'd9, F_TXW = 4'd10, F_RC = 4'd11,
                 F_RCW = 4'd12, F_DRAIN = 4'd13;
reg  [3:0]  st = F_IDLE;
reg         booted = 1'b0;
reg         fr_full = 1'b0, fr_cal = 1'b0;
reg  [1:0]  ri = 2'd0;                                       // rectangle
reg  [1:0]  wt = 2'd0;
assign frame_busy = (st != F_IDLE);
assign px_ok = booted && (st == F_IDLE) && !pend;

always @(posedge clk) begin
    tx_start <= 1'b0;
    rc_go    <= 1'b0;
    rc_stop  <= 1'b0;
    if (rst) begin
        st <= F_IDLE; booted <= 1'b0; pend <= 1'b0; need_full <= 1'b1; have_t <= 1'b0; stop_req <= 1'b0;
    end else begin
        if (pkt_v) begin                                     // the newest packet waits
            if (!p_flags[0]) begin                           // RUN=0
                pend <= 1'b0; need_full <= 1'b1;
                if (st != F_IDLE) stop_req <= 1'b1;
            end else begin
                pend <= 1'b1;
                q_flags <= p_flags; q_hour <= p_hour; q_minute <= p_minute; q_second <= p_second;
                q_day <= p_day; q_month <= p_month; q_year <= p_year; q_weekday <= p_weekday;
                q_lead <= p_lead; q_mdays <= p_mdays; q_pdays <= p_pdays;
            end
        end
        case (st)
        F_IDLE: begin
            stop_req <= 1'b0; wt <= 2'd0;
            if (sd_ok && !booted) begin                      // the waiting screen
                booted <= 1'b1; fr_full <= 1'b1; fr_cal <= 1'b1; st <= F_ANG;
            end else if (sd_ok && pend && !pkt_v) begin
                pend <= 1'b0;
                if (q_full || q_cal || !q_same) begin
                    have_t <= 1'b1; need_full <= 1'b0;
                    flags <= q_flags; hour <= q_hour; minute <= q_minute; second <= q_second;
                    day <= q_day; month <= q_month; year <= q_year; weekday <= q_weekday;
                    lead <= q_lead; mdays <= q_mdays; pdays <= q_pdays;
                    fr_full <= q_full; fr_cal <= q_cal; st <= F_ANG;
                end
            end
        end
        F_ANG: begin                                         // angles settle (two clocks)
            wt <= wt + 1'b1; hi <= 2'd0;
            if (wt == 2'd2) begin wt <= 2'd0; st <= F_H0; end
        end
        F_H0: begin
            ang <= (hi == 2'd0) ? a_h : (hi == 2'd1) ? a_m : a_s;
            st <= F_H1;
        end
        F_H1: begin am_p <= ang * 13'd6214; st <= F_H2; end
        F_H2: begin idx <= am_p[27:16]; st <= F_H3; end      // (a x 6214) >> 16, mod 4096
        F_H3: begin                                          // read sin(idx)
            sin_a <= idx[10] ? ~j0 + 1'b1 : j0;
            fx    <= {idx[11], idx[10] && j0 == 10'd0};
            st <= F_H4;
        end
        F_H4: begin                                          // read cos: sin(idx + 1024)
            sin_a <= idx_c[10] ? ~j0 + 1'b1 : j0;
            fx    <= {idx_c[11], idx_c[10] && j0 == 10'd0};
            fx2   <= fx;
            st <= F_H5;
        end
        F_H5: begin                                          // sin arrives; cos next clock
            sn  <= sin_v; fx2 <= fx;
            st <= F_H6;
        end
        F_H6: begin
            if (wt == 2'd0) begin
                cs <= sin_v; wt <= 2'd1;
            end else if (wt == 2'd1) begin
                p1 <= sn * 9'sd141; p2 <= cs * 9'sd205;
                p3 <= cs * 9'sd141; p4 <= sn * 9'sd205;
                wt <= 2'd2;
            end else begin                                   // shift the hand in at the top
                hv <= {dv, du, cs, sn, hv[191:64]};
                wt <= 2'd0;
                hi <= hi + 1'b1;
                st <= (hi == 2'd2) ? F_TXT : F_H0;
            end
        end
        F_TXT: begin
            tx_start <= 1'b1; tx_cal <= fr_cal; wt <= 2'd0;
            st <= F_TXW;
        end
        F_TXW: begin                                         // busy rises the clock after start
            if (wt != 2'd2) wt <= wt + 1'b1;
            else if (!tx_busy) begin
                ri <= 2'd0; wt <= 2'd0;
                st <= stop_req ? F_DRAIN : F_RC;
            end
        end
        F_RC: begin                                          // full screen, or dial, time, calendar
            rc_go <= 1'b1;
            if (fr_full) begin
                rc_x0 <= 10'd0; rc_x1 <= 10'd639; rc_y0 <= 9'd0; rc_y1 <= 9'd479;
            end else if (ri == 2'd0) begin
                rc_x0 <= wide ? 10'd183 : 10'd154; rc_x1 <= wide ? 10'd457 : 10'd518;
                rc_y0 <= 9'd32; rc_y1 <= 9'd395;
            end else if (ri == 2'd1) begin
                rc_x0 <= bx; rc_x1 <= bx + 10'd255; rc_y0 <= BY; rc_y1 <= BY + 9'd63;
            end else begin
                rc_x0 <= ax; rc_x1 <= ax + 10'd159; rc_y0 <= ay; rc_y1 <= ay + 9'd191;
            end
            wt <= 2'd0;
            st <= F_RCW;
        end
        F_RCW: begin
            if (wt != 2'd2) wt <= wt + 1'b1;
            else if (stop_req) begin
                rc_stop <= 1'b1; st <= F_DRAIN;
            end else if (!rc_busy) begin
                ri <= ri + 1'b1;
                st <= (fr_full || ri == 2'd2 || (ri == 2'd1 && !fr_cal)) ? F_DRAIN : F_RC;
            end
        end
        F_DRAIN: if (out_idle && !rc_busy) st <= F_IDLE;     // every pixel written
        default: st <= F_IDLE;
        endcase
    end
end

endmodule

`default_nettype wire
