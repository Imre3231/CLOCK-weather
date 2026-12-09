`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// w7_text -- composes the text canvas, 64K x {0, colour[2:0], coverage[3:0]}:
//   region A  0x0000-0xBFFF  256 x 192  the calendar (only when cal)
//   region B  0xC000-0xFFFF  256 x 64   the digital time or a message
// A region is cleared, then its strings drawn: a string is measured (sum of
// advances), placed by its alignment and drawn glyph by glyph; a pixel is
// written where its coverage beats the canvas (model/w7model.py, draw_text).
// Strings: 0 header, 1-2 arrows, 3-9 weekdays, 10-51 day numbers, 52 time.
// hu: Hungarian header ("2012. november"), weekday names and SDRAM message.
// ============================================================================
module w7_text (
    input  wire        clk,
    input  wire        start,                  // pulse; the inputs below hold until !busy
    input  wire        cal,                    // compose the calendar too
    input  wire        fset,                   // fonts and layout: 0 = 4:3, 1 = 16:9
    input  wire        have_t,                 // a time is shown (else the calendar is empty)
    input  wire        post_fail,              // show the SDRAM message
    input  wire        hour12,
    input  wire        monday,
    input  wire        hu,
    input  wire [4:0]  hour,
    input  wire [5:0]  minute,
    input  wire [5:0]  second,
    input  wire [4:0]  day,
    input  wire [3:0]  month,
    input  wire [6:0]  year,
    input  wire [2:0]  lead,
    input  wire [4:0]  mdays,
    input  wire [4:0]  pdays,
    output reg         busy = 1'b0,
    output reg  [15:0] cv_a = 16'd0,           // canvas port A, read latency 1
    output reg         cv_we = 1'b0,
    output reg  [7:0]  cv_d = 8'd0,
    input  wire [7:0]  cv_q
);

localparam [2:0] T_TEXT = 3'd0, T_GREY = 3'd1, T_TODAY = 3'd2, T_TIME = 3'd3, T_ARROW = 3'd4, T_WARN = 3'd5;
localparam [1:0] AL_L = 2'd0, AL_R = 2'd1, AL_C = 2'd2;
localparam [5:0] MSG_N = 6'd35;                // the longer message; the ROM pads with NUL

// ---------------------------------------------------------------- calendar layout, region relative
wire [7:0] hdr_x  = fset ? 8'd76  : 8'd72;     // header centre
wire [7:0] hdr_y  = fset ? 8'd15  : 8'd13;     // header and arrow baseline
wire [7:0] alx    = fset ? 8'd4   : 8'd3;      // left arrow, left aligned
wire [7:0] arx    = fset ? 8'd149 : 8'd141;    // right arrow, right aligned
wire [7:0] col_r0 = fset ? 8'd21  : 8'd18;     // column 0's right edge: c0 + pitch - rmarg
wire [7:0] pitch  = fset ? 8'd21  : 8'd20;
wire [7:0] wd_y   = fset ? 8'd41  : 8'd36;     // weekday baseline
wire [7:0] wd_c   = fset ? 8'd7   : 8'd6;      // column centre, left of col_r0's edge
wire [7:0] row_y0 = fset ? 8'd64  : 8'd56;     // first day row baseline
wire [7:0] rowp   = fset ? 8'd22  : 8'd19;

// ---------------------------------------------------------------- ROMs
reg  [9:0]  met_a = 10'd0;
wire [30:0] met_q;
reg  [13:0] gly_a = 14'd0;
wire [15:0] gly_q;
reg  [9:0]  str_a;
wire [7:0]  str_q;
reg  [1:0]  font = 2'd0;
wire [4:0]  f_h, f_base;
w7_met_rom   met_u (.clk(clk), .a(met_a), .q(met_q));
w7_glyph_rom gly_u (.clk(clk), .a(gly_a), .q(gly_q));
w7_str_rom   str_u (.clk(clk), .a(str_a), .q(str_q));
w7_font_hb   hb_u  (.f({fset, font}), .height(f_h), .baseline(f_base));

// ---------------------------------------------------------------- string state
reg  [5:0]  s = 6'd0;                          // string
reg  [5:0]  k = 6'd0, n = 6'd0;                // character, string length
reg         measure = 1'b0;                    // first pass: width only
reg         reg_b = 1'b0;                      // region being composed
reg  [2:0]  col = 3'd0;                        // weekday / day column
reg  [7:0]  cx = 8'd0, cy = 8'd0;              // its right edge, the day row's baseline
reg  [2:0]  colour = 3'd0;
reg  [1:0]  align = 2'd0;
reg  [7:0]  ref_x = 8'd0, base_y = 8'd0;
reg  [9:0]  width = 10'd0;
reg  signed [11:0] pen = 12'sd0;

// ---------------------------------------------------------------- numbers
wire [5:0]  dcell = s - 6'd10;                 // day cell of strings 10..51
wire [6:0]  c7 = {1'b0, dcell};
wire [6:0]  l7 = {4'd0, lead};
wire [6:0]  m7 = {2'd0, mdays};
wire        d_pre  = c7 < l7;                  // previous month
wire        d_post = c7 >= l7 + m7;            // next month
wire [6:0]  dnum = d_pre ? {2'd0, pdays} - l7 + c7 + 7'd1 : d_post ? c7 - l7 - m7 + 7'd1 : c7 - l7 + 7'd1;
wire [2:0]  dcol = (d_pre || d_post) ? T_GREY : (dnum == {2'd0, day}) ? T_TODAY : T_TEXT;

wire [4:0]  h12 = (hour > 5'd12) ? hour - 5'd12 : (hour == 5'd0) ? 5'd12 : hour;
wire [4:0]  hsh = hour12 ? h12 : hour;
wire [3:0]  dt_c, du_c, ht_c, hu_c, mt_c, mu_c, st_c, su_c, yt_c, yu_c;
w7_dec dec_d (.n(dnum),           .t(dt_c), .u(du_c));
w7_dec dec_h (.n({2'd0, hsh}),    .t(ht_c), .u(hu_c));
w7_dec dec_m (.n({1'd0, minute}), .t(mt_c), .u(mu_c));
w7_dec dec_s (.n({1'd0, second}), .t(st_c), .u(su_c));
w7_dec dec_y (.n(year),           .t(yt_c), .u(yu_c));
reg  [3:0]  d_t = 0, d_u = 0, h_t = 0, h_u = 0, m_t = 0, m_u = 0, s_t = 0, s_u = 0, y_t = 0, y_u = 0;
always @(posedge clk) begin                    // digits a clock after s or the inputs change
    d_t <= dt_c; d_u <= du_c; h_t <= ht_c; h_u <= hu_c; m_t <= mt_c;
    m_u <= mu_c; s_t <= st_c; s_u <= su_c; y_t <= yt_c; y_u <= yu_c;
end

// ---------------------------------------------------------------- character k of string s
reg         from_rom;                          // from the string ROM, else ch_c
reg  [7:0]  ch_c;
wire [3:0]  mon_i = month - 4'd1;
wire [2:0]  wd_i  = (col == 3'd6 && monday) ? 3'd0 : col + {2'd0, monday};
wire [3:0]  k_hu = k[3:0] - 4'd6;              // Hungarian month name character
always @(*) begin
    from_rom = 1'b0; str_a = 10'd0; ch_c = 8'd0;
    if (s == 6'd0 && hu) begin                 // "2012. november", the name at 0x200 + 16 x month
        if (k >= 6'd6) begin from_rom = 1'b1; str_a = {2'b10, mon_i, k_hu}; end
        else case (k)
        6'd0:    ch_c = 8'h32;                 // 2
        6'd1:    ch_c = 8'h30;                 // 0
        6'd2:    ch_c = {4'h3, y_t};
        6'd3:    ch_c = {4'h3, y_u};
        6'd4:    ch_c = 8'h2E;                 // .
        default: ch_c = 8'h20;
        endcase
    end else if (s == 6'd0) begin              // "November, 2012", the name at 16 x month
        if (k < 6'd9) begin from_rom = 1'b1; str_a = {2'b00, mon_i, k[3:0]}; end
        else case (k)
        6'd9:    ch_c = 8'h2C;                 // ,
        6'd10:   ch_c = 8'h20;
        6'd11:   ch_c = 8'h32;                 // 2
        6'd12:   ch_c = 8'h30;                 // 0
        6'd13:   ch_c = {4'h3, y_t};
        default: ch_c = {4'h3, y_u};
        endcase
    end else if (s == 6'd1) ch_c = 8'h01;      // arrows
    else if (s == 6'd2) ch_c = 8'h02;
    else if (s < 6'd10) begin                  // weekday names, at 0x0C0 (0x0E0 Hungarian) + 4 x day
        from_rom = 1'b1; str_a = {4'b0011, hu, wd_i, k[1:0]};
    end else if (s < 6'd52)                    // the day number, no leading zero
        ch_c = (k == 6'd0) ? ((d_t == 4'd0) ? 8'h00 : {4'h3, d_t}) : {4'h3, d_u};
    else if (post_fail || !have_t) begin       // messages at 0x100 + 64 x (wait, SDRAM, SDRAM Hungarian)
        from_rom = 1'b1; str_a = {2'b01, post_fail & hu, post_fail & !hu, k};
    end else case (k)                          // "8:38:02 AM" or "08:38:02"
        6'd0:    ch_c = (hour12 && h_t == 4'd0) ? 8'h00 : {4'h3, h_t};
        6'd1:    ch_c = {4'h3, h_u};
        6'd2:    ch_c = 8'h3A;                 // :
        6'd3:    ch_c = {4'h3, m_t};
        6'd4:    ch_c = {4'h3, m_u};
        6'd5:    ch_c = 8'h3A;
        6'd6:    ch_c = {4'h3, s_t};
        6'd7:    ch_c = {4'h3, s_u};
        6'd8:    ch_c = 8'h20;
        6'd9:    ch_c = (hour < 5'd12) ? 8'h41 : 8'h50;   // A / P
        default: ch_c = 8'h4D;                 // M
    endcase
end
wire [7:0]  chr = from_rom ? str_q : ch_c;     // valid the clock after S_CH

// ---------------------------------------------------------------- glyph pixels
reg  [13:0] g_off = 14'd0;
reg  [5:0]  g_adv = 6'd0, g_iw = 6'd0;
reg  signed [5:0] g_ix = 6'sd0;
reg  [5:0]  gx = 6'd0;                         // column and row in the glyph
reg  [4:0]  gy = 5'd0;
reg  [9:0]  gp = 10'd0;                        // pixel index, gy x iw + gx
reg  signed [11:0] px = 12'sd0, py = 12'sd0;
wire signed [11:0] px_n = pen + g_ix + $signed({6'd0, gx});
wire signed [11:0] py_n = $signed({4'd0, base_y}) - $signed({7'd0, f_base}) + $signed({7'd0, gy});
wire        in_rgn = (px >= 0) && (px < 256) && (py >= 0) && (py < (reg_b ? 64 : 192));
reg  [3:0]  nib;
always @(*) case (gp[1:0])                     // 4 pixels a word, high nibble first
    2'd0:    nib = gly_q[15:12];
    2'd1:    nib = gly_q[11:8];
    2'd2:    nib = gly_q[7:4];
    default: nib = gly_q[3:0];
endcase

// ---------------------------------------------------------------- the composer
localparam [3:0] S_IDLE = 4'd0, S_CLR = 4'd1, S_STR = 4'd2, S_CH = 4'd3, S_CHQ = 4'd4, S_MET = 4'd5,
                 S_METQ = 4'd6, S_GLY = 4'd7, S_W = 4'd8, S_PUT = 4'd9, S_NEXT = 4'd10, S_END = 4'd11;
reg  [3:0]  st = S_IDLE;
wire [15:0] last = reg_b ? 16'hFFFF : 16'hBFFF;

always @(posedge clk) begin
    cv_we <= 1'b0;
    case (st)
    S_IDLE: if (start) begin
        busy <= 1'b1; reg_b <= !cal;
        cv_a <= cal ? 16'h0000 : 16'hC000; cv_d <= 8'd0; cv_we <= 1'b1;
        st <= S_CLR;
    end
    S_CLR: if (cv_a != last) begin             // clear: a word a clock
        cv_a <= cv_a + 1'b1; cv_we <= 1'b1;
    end else if (!reg_b && !have_t) begin      // no date: the calendar stays empty
        reg_b <= 1'b1; cv_a <= 16'hC000; cv_we <= 1'b1;
    end else begin
        s <= reg_b ? 6'd52 : 6'd0;
        col <= 3'd0; cx <= col_r0; cy <= row_y0;
        st <= S_STR;
    end
    S_STR: begin                               // the string's font, colour and place
        k <= 6'd0; width <= 10'd0; measure <= 1'b1;
        if (s == 6'd0) begin
            font <= 2'd1; colour <= T_TEXT; align <= AL_C; ref_x <= hdr_x; base_y <= hdr_y;
            n <= hu ? 6'd16 : 6'd15;
        end else if (s < 6'd3) begin
            font <= 2'd1; colour <= T_ARROW; align <= (s == 6'd1) ? AL_L : AL_R;
            ref_x <= (s == 6'd1) ? alx : arx; base_y <= hdr_y; n <= 6'd1;
        end else if (s < 6'd10) begin          // weekday names: right aligned, centred in Hungarian
            font <= 2'd0; colour <= T_TEXT; align <= hu ? AL_C : AL_R;
            ref_x <= hu ? cx - wd_c : cx; base_y <= wd_y; n <= 6'd3;
        end else if (s < 6'd52) begin
            font <= 2'd0; colour <= dcol; align <= AL_R; ref_x <= cx; base_y <= cy; n <= 6'd2;
        end else if (post_fail || !have_t) begin
            font <= 2'd1; colour <= post_fail ? T_WARN : T_GREY; align <= AL_C;
            ref_x <= 8'd128; base_y <= 8'd30; n <= MSG_N;
        end else begin
            font <= 2'd2; colour <= T_TIME; align <= AL_C;
            ref_x <= 8'd128; base_y <= 8'd37; n <= hour12 ? 6'd11 : 6'd8;
        end
        st <= S_CH;
    end
    S_CH:  st <= S_CHQ;                        // the string ROM reads character k
    S_CHQ: begin                               // NUL: nothing to measure or draw
        met_a <= {fset, font, chr[6:0]};
        st <= (chr == 8'd0) ? S_NEXT : S_MET;
    end
    S_MET: st <= S_METQ;                       // the metrics ROM reads
    S_METQ: begin
        g_off <= met_q[30:17]; g_adv <= met_q[16:11]; g_ix <= {met_q[10], met_q[10:6]}; g_iw <= met_q[5:0];
        gx <= 6'd0; gy <= 5'd0; gp <= 10'd0;
        if (measure) begin
            width <= width + met_q[16:11]; st <= S_NEXT;
        end else if (met_q[5:0] == 6'd0) begin // no ink: a space
            pen <= pen + $signed({6'd0, met_q[16:11]}); st <= S_NEXT;
        end else st <= S_GLY;
    end
    S_GLY: begin                               // glyph word and canvas entry of pixel gp
        gly_a <= g_off + gp[9:2];
        px <= px_n; py <= py_n;
        cv_a <= reg_b ? {2'b11, py_n[5:0], px_n[7:0]} : {py_n[7:0], px_n[7:0]};
        st <= S_W;
    end
    S_W: st <= S_PUT;                          // both reads in flight
    S_PUT: begin
        if (in_rgn && nib != 4'd0 && nib > cv_q[3:0]) begin
            cv_we <= 1'b1; cv_d <= {1'b0, colour, nib};
        end
        gp <= gp + 1'b1;
        st <= S_GLY;
        if (gx + 1'b1 != g_iw) gx <= gx + 1'b1;
        else begin
            gx <= 6'd0; gy <= gy + 1'b1;
            if (gy + 1'b1 == f_h) begin
                pen <= pen + $signed({6'd0, g_adv}); st <= S_NEXT;
            end
        end
    end
    S_NEXT: if (k + 1'b1 != n) begin           // next character, second pass, or done
        k <= k + 1'b1; st <= S_CH;
    end else if (measure) begin
        measure <= 1'b0; k <= 6'd0;
        case (align)
        AL_L:    pen <= $signed({4'd0, ref_x});
        AL_R:    pen <= $signed({4'd0, ref_x}) - $signed({2'd0, width});
        default: pen <= $signed({4'd0, ref_x}) - $signed({3'd0, width[9:1]});
        endcase
        st <= S_CH;
    end else st <= S_END;
    S_END: begin                               // next string
        if (s >= 6'd3) begin                   // weekday and day columns
            if (col == 3'd6) begin
                col <= 3'd0; cx <= col_r0;
                if (s >= 6'd10) cy <= cy + rowp;
            end else begin
                col <= col + 1'b1; cx <= cx + pitch;
            end
        end
        if (s == 6'd51) begin                  // calendar done: the time
            reg_b <= 1'b1; cv_a <= 16'hC000; cv_d <= 8'd0; cv_we <= 1'b1; st <= S_CLR;
        end else if (s == 6'd52) begin
            busy <= 1'b0; st <= S_IDLE;
        end else begin
            s <= s + 1'b1; st <= S_STR;
        end
    end
    default: st <= S_IDLE;
    endcase
end

endmodule

// ============================================================================
// w7_dec -- tens and units of n < 100
// ============================================================================
module w7_dec (
    input  wire [6:0] n,
    output reg  [3:0] t,
    output wire [3:0] u
);
always @(*)
    if      (n >= 7'd90) t = 4'd9;
    else if (n >= 7'd80) t = 4'd8;
    else if (n >= 7'd70) t = 4'd7;
    else if (n >= 7'd60) t = 4'd6;
    else if (n >= 7'd50) t = 4'd5;
    else if (n >= 7'd40) t = 4'd4;
    else if (n >= 7'd30) t = 4'd3;
    else if (n >= 7'd20) t = 4'd2;
    else if (n >= 7'd10) t = 4'd1;
    else                 t = 4'd0;
wire [6:0] t10 = {t, 3'd0} + {2'd0, t, 1'b0};  // 10 t
wire [6:0] ud = n - t10;
assign u = ud[3:0];
endmodule

`default_nettype wire
