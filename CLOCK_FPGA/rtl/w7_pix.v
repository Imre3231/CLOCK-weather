`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// w7_pix -- one pixel a clock: the colour of frame pixel (x, y), 57 clocks on.
// Layers, back to front: background, calendar rule and today box, the dial's
// drop shadow, bezel, edge and inner lines, face with glass, minute dots,
// hour marks, hand shadows, hour, minute and second hands, cap, text canvas.
// Coordinates in 1/64 pixel (Q.6); alphas 0..256; every blend is
// c + (((C - c) * a) >>> 8) per channel (w7_blend), as model/w7model.py.
// ============================================================================
module w7_pix (
    input  wire        clk,
    input  wire        in_v,
    input  wire [9:0]  in_x,
    input  wire [8:0]  in_y,
    input  wire [18:0] in_a,                   // frame-buffer address, passed through
    // frame constants, stable during a scan
    input  wire        wide,                   // 16:9: x scaled by 4/3
    input  wire        show_hands,
    input  wire        show_cal,               // rule and today box
    input  wire [9:0]  cxf,                    // dial centre x
    input  wire [9:0]  ax,                     // canvas region A origin
    input  wire [8:0]  ay,
    input  wire [9:0]  bx,                     // canvas region B origin (y = 394)
    input  wire [9:0]  rule_x0,
    input  wire [9:0]  rule_x1,
    input  wire [8:0]  rule_y,
    input  wire [9:0]  box_x0,
    input  wire [9:0]  box_x1,
    input  wire [8:0]  box_y0,
    input  wire [8:0]  box_y1,
    input  wire [191:0] hv,                    // hands 0..2: {sn, cs, du, dv} x 16 bits, hand 0 lowest
    // canvas read port, data a clock after the address
    output reg  [15:0] cv_a = 16'd0,
    input  wire [7:0]  cv_q,
    // result
    output wire        out_v,
    output wire [18:0] out_a,
    output wire [23:0] out_rgb
);

// ---------------------------------------------------------------- constants (model/w7model.py)
localparam [23:0] BG_T = 24'hFFFFFF, BG_B = 24'hE9EEF3, SHADOW = 24'h000000;
localparam [23:0] BZ_LT = 24'hF7F8FA, BZ_DK = 24'hA7AEB7, BZ_EDGE = 24'h6E7681, BZ_IN = 24'h9097A0;
localparam [23:0] FACE_T = 24'hF7F8FA, FACE_B = 24'hD5E1E8, GLASS = 24'hFFFFFF;
localparam [23:0] DOT = 24'hAEB8C1, MARK = 24'h3B4E59, HAND = 24'h2F434E, SEC = 24'h26292C;
localparam [23:0] CAP = 24'h1F313A, CAP_HL = 24'h788C96;
localparam [23:0] TODAY_FT = 24'hE4F0FD, TODAY_FB = 24'hC9DFFA, TODAY_EDGE = 24'h6C9BD6, RULE = 24'hDCE2E8;
localparam integer CY = 212, BY = 394;
localparam integer R64 = 10880, RF64 = 10240, R_SH = 11328, GL_R = 15872, R_CAP = 416;
localparam integer RD = 9165, RHO2 = 12544, RCM = 9011, HLM = 666, HWM = 109;

function [23:0] tpal(input [2:0] i);           // text colours
    case (i)
    3'd1:    tpal = 24'h8E8E8E;                // other months
    3'd2:    tpal = 24'h1D5DB0;                // today
    3'd3:    tpal = 24'h3A4651;                // digital time
    3'd4:    tpal = 24'h282828;                // arrows
    3'd5:    tpal = 24'hC41E1E;                // warning
    default: tpal = 24'h1E1E1E;                // text
    endcase
endfunction

function [8:0] txa(input [3:0] c);             // 4-bit coverage -> alpha, (c * 256 + 7) / 15
    case (c)
    4'd0: txa = 9'd0;   4'd1: txa = 9'd17;  4'd2: txa = 9'd34;  4'd3: txa = 9'd51;
    4'd4: txa = 9'd68;  4'd5: txa = 9'd85;  4'd6: txa = 9'd102; 4'd7: txa = 9'd119;
    4'd8: txa = 9'd137; 4'd9: txa = 9'd154; 4'd10: txa = 9'd171; 4'd11: txa = 9'd188;
    4'd12: txa = 9'd205; 4'd13: txa = 9'd222; 4'd14: txa = 9'd239; default: txa = 9'd256;
    endcase
endfunction

function [8:0] cov(input signed [19:0] d);     // signed distance (Q.6) -> alpha: clamp(32 - d, 0, 64) * 4
    reg signed [20:0] t;
    begin
        t = 21'sd32 - d;
        cov = (t < 0) ? 9'd0 : (t > 64) ? 9'd256 : {t[6:0], 2'b00};
    end
endfunction

function signed [19:0] sabs(input signed [19:0] v);
    sabs = (v < 0) ? -v : v;
endfunction

// ---------------------------------------------------------------- T1: Q.6 coordinates, canvas address, row values
reg         v0 = 1'b0;
reg  [9:0]  x0 = 10'd0;
reg  [8:0]  y0 = 9'd0;
reg  [18:0] a0 = 19'd0;
always @(posedge clk) begin v0 <= in_v; x0 <= in_x; y0 <= in_y; a0 <= in_a; end

reg  signed [17:0] X0 = 0, Y1 = 0;
reg  [8:0]  tbg1 = 9'd0, tbox1 = 9'd0;
reg         rule1 = 1'b0, inb1 = 1'b0, edge1 = 1'b0;
wire        inA = (x0 >= ax) && (x0 < ax + 10'd256) && (y0 >= ay) && (y0 < ay + 9'd192);
wire        inB = (x0 >= bx) && (x0 < bx + 10'd256) && (y0 >= BY) && (y0 < BY + 64);
wire [17:0] bg_m = y0 * 9'd137;
wire [12:0] box_m = (y0 - box_y0) * 4'd14;
reg         cv_on1 = 1'b0;

always @(posedge clk) begin
    X0 <= $signed({8'd0, x0} - {8'd0, cxf}) * 64 + 32;
    Y1 <= $signed({9'd0, y0}) * 64 - CY * 64 + 32;
    cv_on1 <= inA || inB;
    cv_a <= inA ? {y0[7:0] - ay[7:0], x0[7:0] - ax[7:0]}
                : {2'b11, y0[5:0] - 6'd10, x0[7:0] - bx[7:0]};       // B rows start at 394 = 384 + 10
    tbg1 <= (bg_m[17:8] > 10'd256) ? 9'd256 : bg_m[16:8];
    tbox1 <= (box_m > 13'd256) ? 9'd256 : box_m[8:0];
    rule1 <= show_cal && (y0 == rule_y) && (x0 >= rule_x0) && (x0 <= rule_x1);
    inb1 <= show_cal && (x0 >= box_x0) && (x0 <= box_x1) && (y0 >= box_y0) && (y0 <= box_y1);
    edge1 <= (x0 == box_x0) || (x0 == box_x1) || (y0 == box_y0) || (y0 == box_y1);
end

// ---------------------------------------------------------------- T3: X (4/3 for 16:9), background, today fill, text
reg  signed [35:0] Xm2 = 0;
reg  signed [17:0] X02 = 0, Y2 = 0, X3 = 0, Y3 = 0;
reg  [2:0]  tci3 = 3'd0;
reg  [8:0]  ta3 = 9'd0;
reg         cv_on1_d = 1'b0;
always @(posedge clk) begin
    cv_on1_d <= cv_on1;
    Xm2 <= X0 * $signed(18'sd87381);
    X02 <= X0; Y2 <= Y1;
    X3 <= wide ? Xm2 >>> 16 : X02;
    Y3 <= Y2;
    tci3 <= cv_q[6:4];
    ta3 <= cv_on1_d ? txa(cv_q[3:0]) : 9'd0;
end

wire [23:0] bg3, fill3;
w7_blend bg_u   (.clk(clk), .c(BG_T), .col(BG_B), .a(tbg1), .q(bg3));
w7_blend fill_u (.clk(clk), .c(TODAY_FT), .col(TODAY_FB), .a(tbox1), .q(fill3));
reg  rule3 = 1'b0, inb3 = 1'b0, edge3 = 1'b0, rule2 = 1'b0, inb2 = 1'b0, edge2 = 1'b0;
reg  [23:0] base4 = 24'd0;
always @(posedge clk) begin
    rule2 <= rule1; inb2 <= inb1; edge2 <= edge1;
    rule3 <= rule2; inb3 <= inb2; edge3 <= edge2;
    base4 <= rule3 ? RULE : (inb3 && edge3) ? TODAY_EDGE : inb3 ? fill3 : bg3;
end

// ---------------------------------------------------------------- T4..T20: CORDICs (radius, angle) and hands (T4..T11)
wire [16:0] r20, rs20, rg20;
wire [15:0] th20;
w7_cordic c0_u (.clk(clk), .x_in(-{{2{Y3[17]}}, Y3}), .y_in({{2{X3[17]}}, X3}), .r(r20), .z(th20));
w7_cordic c1_u (.clk(clk), .x_in({{2{X3[17]}}, X3} - 20'sd128), .y_in({{2{Y3[17]}}, Y3} - 20'sd256),
                .r(rs20), .z());
w7_cordic c2_u (.clk(clk), .x_in({{2{X3[17]}}, X3} + 20'sd5632), .y_in({{2{Y3[17]}}, Y3} + 20'sd12800),
                .r(rg20), .z());

wire signed [17:0] hd0, hd1, hd2;
wire [6:0]         hs0, hs1, hs2;
w7_hand #(.L(5325), .T(0), .HW0(218), .SL(-1108)) h0_u (.clk(clk), .X(X3), .Y(Y3),
    .sn(hv[15:0]),    .cs(hv[31:16]),   .du(hv[47:32]),   .dv(hv[63:48]),   .d(hd0), .sh(hs0));
w7_hand #(.L(8192), .T(0), .HW0(179), .SL(-664))  h1_u (.clk(clk), .X(X3), .Y(Y3),
    .sn(hv[79:64]),   .cs(hv[95:80]),   .du(hv[111:96]),  .dv(hv[127:112]), .d(hd1), .sh(hs1));
w7_hand #(.L(9216), .T(2458), .HW0(54), .SL(0))   h2_u (.clk(clk), .X(X3), .Y(Y3),
    .sn(hv[143:128]), .cs(hv[159:144]), .du(hv[175:160]), .dv(hv[191:176]), .d(hd2), .sh(hs2));

// ---------------------------------------------------------------- T4..T11: bezel and face gradients, cap colour
reg  signed [35:0] pb1 = 0, pb2 = 0, pf = 0, qx = 0, qy = 0;
reg  [8:0]  tb5 = 9'd0, tf5 = 9'd0;
reg  [16:0] q5 = 17'd0;
reg  [25:0] qm6 = 26'd0;
reg  [8:0]  tc07 = 9'd0, tc9 = 9'd0;
reg  [16:0] tcm8 = 17'd0;
wire signed [36:0] tbs = (pb1 + pb2) >>> 16;
wire signed [36:0] tfs = pf >>> 16;
wire        [36:0] qs  = qx + qy;
wire signed [17:0] Xc = X3 + 18'sd128, Yc = Y3 + 18'sd128;

always @(posedge clk) begin
    pb1 <= Y3 * $signed(18'sd848);
    pb2 <= X3 * $signed(18'sd385);
    pf  <= (Y3 + 18'sd10240) * $signed(18'sd819);
    qx  <= Xc * Xc;
    qy  <= Yc * Yc;
    tb5 <= (tbs < -128) ? 9'd0 : (tbs > 128) ? 9'd256 : tbs[8:0] + 9'd128;
    tf5 <= (tfs < 0) ? 9'd0 : (tfs > 256) ? 9'd256 : tfs[8:0];
    q5  <= (qs > 37'd131071) ? 17'd131071 : qs[16:0];
    qm6 <= q5 * 9'd202;
    tc07 <= (qm6[25:16] > 10'd256) ? 9'd0 : 9'd256 - qm6[24:16];
    tcm8 <= tc07 * 8'd154;
    tc9 <= tcm8[16:8];
end

wire [23:0] bez0_8, face0_8, capc_11;
reg  [8:0]  tb6 = 9'd0, tf6 = 9'd0;
always @(posedge clk) begin tb6 <= tb5; tf6 <= tf5; end
w7_blend bez0_u  (.clk(clk), .c(BZ_LT), .col(BZ_DK), .a(tb6), .q(bez0_8));
w7_blend face0_u (.clk(clk), .c(FACE_T), .col(FACE_B), .a(tf6), .q(face0_8));
w7_blend capc_u  (.clk(clk), .c(CAP), .col(CAP_HL), .a(tc9), .q(capc_11));

// ---------------------------------------------------------------- T21..T30: ticks, distances, alphas
reg         hour21 = 1'b0;
reg  signed [10:0] df21 = 0;
reg  [13:0] rc21 = 14'd0;
reg  [9:0]  uds21 = 10'd0;
reg  signed [17:0] gd21 = 0;
reg  [16:0] e21 = 17'd0;
reg  signed [19:0] dbz21 = 0, dedge21 = 0, din21 = 0, dface21 = 0, dcap21 = 0, drd21 = 0, drm21 = 0;

wire [9:0]  f20  = th20[9:0];
wire [5:0]  tk20 = th20[15:10];
wire [5:0]  nt20 = f20[9] ? ((tk20 == 6'd59) ? 6'd0 : tk20 + 6'd1) : tk20;
wire signed [19:0] r20s = {3'd0, r20};
wire signed [19:0] eraw = r20s - (RF64 + 224);
wire signed [19:0] dsh  = R_SH - {3'd0, rs20};

function hour_tick(input [5:0] n);             // n mod 5 == 0
    case (n)
    6'd0, 6'd5, 6'd10, 6'd15, 6'd20, 6'd25, 6'd30, 6'd35, 6'd40, 6'd45, 6'd50, 6'd55: hour_tick = 1'b1;
    default: hour_tick = 1'b0;
    endcase
endfunction

always @(posedge clk) begin
    hour21  <= hour_tick(nt20);
    df21    <= f20[9] ? $signed({1'b0, f20}) - 11'sd1024 : $signed({1'b0, f20});
    rc21    <= (r20 > 17'd16383) ? 14'd16383 : r20[13:0];
    uds21   <= (dsh < 0) ? 10'd0 : (dsh > 576) ? 10'd576 : dsh[9:0];
    gd21    <= GL_R - $signed({1'b0, rg20});
    e21     <= (eraw < 0) ? -eraw : eraw;
    dbz21   <= r20s - R64;
    dedge21 <= sabs(r20s - R64 + 51) - 51;
    din21   <= sabs(r20s - RF64 - 38) - 38;
    dface21 <= r20s - RF64;
    dcap21  <= r20s - R_CAP;
    drd21   <= r20s - RD;
    drm21   <= sabs(r20s - RCM) - HLM;
end

reg  [30:0] rkm22 = 0;
reg  [19:0] uu22 = 0;
reg  signed [24:0] ggm22 = 0;
reg  [23:0] hlm22 = 0;
reg  [8:0]  abz22 = 0, aedge22 = 0, ain22 = 0, aface22 = 0, acap22 = 0;
reg  signed [8:0] drc22 = 0;
always @(posedge clk) begin
    rkm22   <= rc21 * 11'd1716;
    uu22    <= uds21 * uds21;
    ggm22   <= gd21 * $signed(8'sd57);
    hlm22   <= e21 * 7'd77;
    abz22   <= cov(dbz21);
    aedge22 <= cov(dedge21);
    ain22   <= cov(din21);
    aface22 <= cov(dface21);
    acap22  <= cov(dcap21);
    drc22   <= (drd21 < -255) ? -9'sd255 : (drd21 > 255) ? 9'sd255 : drd21[8:0];
end

reg  [16:0] rk23 = 0;
reg  [17:0] uu23 = 0;
reg  [8:0]  ga023 = 0, hl023 = 0;
reg  [16:0] aem23 = 0;
wire signed [24:0] ggs = ggm22 >>> 8;
wire [17:0] hls = hlm22[23:6];
always @(posedge clk) begin
    rk23  <= rkm22[24:8];
    uu23  <= uu22[19:2];
    ga023 <= (ggs < 0) ? 9'd0 : (ggs > 256) ? 9'd256 : ggs[8:0];
    hl023 <= (hls > 18'd256) ? 9'd0 : 9'd256 - hls[8:0];
    aem23 <= aedge22 * 8'd230;
end

reg  signed [28:0] dpm24 = 0;
reg  [29:0] adsm24 = 0;
reg  [16:0] gam24 = 0, hlmm24 = 0;
reg  [8:0]  aedge24 = 0;
reg  signed [10:0] df23 = 0, df22 = 0;
always @(posedge clk) begin
    df22 <= df21; df23 <= df22;
    dpm24   <= $signed({1'b0, rk23}) * df23;
    adsm24  <= uu23 * 12'd2848;
    gam24   <= ga023 * 8'd141;
    hlmm24  <= hl023 * 8'd154;
    aedge24 <= aem23[16:8];
end

reg  signed [12:0] dp25 = 0;
reg  [8:0]  ads25 = 0, ga25 = 0, hl25 = 0;
always @(posedge clk) begin
    dp25  <= dpm24 >>> 16;
    ads25 <= {1'b0, adsm24[29:22]};
    ga25  <= gam24[16:8];
    hl25  <= hlmm24[16:8];
end

// bezel and face with their highlights (T25 -> T27)
wire [23:0] bez0_25, face0_25, bez27, face27;
w7_dly #(.W(24), .N(17)) bez0_d  (.clk(clk), .d(bez0_8),  .q(bez0_25));
w7_dly #(.W(24), .N(17)) face0_d (.clk(clk), .d(face0_8), .q(face0_25));
w7_blend bez_u  (.clk(clk), .c(bez0_25),  .col(BZ_LT), .a(hl25), .q(bez27));
w7_blend face_u (.clk(clk), .c(face0_25), .col(GLASS), .a(ga25), .q(face27));

// minute dots and hour marks
wire        hour25;
wire signed [8:0]  drc25;
wire signed [19:0] drm25;
w7_dly #(.W(1),  .N(4)) hour_d (.clk(clk), .d(hour21), .q(hour25));
w7_dly #(.W(9),  .N(3)) drc_d  (.clk(clk), .d(drc22),  .q(drc25));
w7_dly #(.W(20), .N(4)) drm_d  (.clk(clk), .d(drm21),  .q(drm25));

reg  signed [8:0]  dpc26 = 0, drc26 = 0;
reg  signed [19:0] dm26 = 0;
reg                hour26 = 1'b0, hour27 = 1'b0, hour28 = 1'b0, hour29 = 1'b0;
wire signed [19:0] adp = (dp25 < 0) ? -dp25 : dp25;
always @(posedge clk) begin
    dpc26  <= (dp25 < -255) ? -9'sd255 : (dp25 > 255) ? 9'sd255 : dp25[8:0];
    drc26  <= drc25;
    dm26   <= ((adp - HWM) > drm25) ? adp - HWM : drm25;
    hour26 <= hour25; hour27 <= hour26; hour28 <= hour27; hour29 <= hour28;
end

reg  [15:0] sqa27 = 0, sqb27 = 0;
reg  [8:0]  amark27 = 0;
reg  [16:0] sq28 = 0;
reg  signed [27:0] ddm29 = 0;
reg  [8:0]  adot30 = 0, amark28 = 0, amark29 = 0, amark30 = 0;
wire signed [27:0] dd29 = ddm29 >>> 16;
always @(posedge clk) begin
    sqa27   <= drc26 * drc26;
    sqb27   <= dpc26 * dpc26;
    amark27 <= hour26 ? cov(dm26) : 9'd0;
    sq28    <= sqa27 + sqb27;
    ddm29   <= ($signed({1'b0, sq28}) - RHO2) * $signed(10'sd293);   // x 1 / (2 rho), Q.16
    adot30  <= hour29 ? 9'd0 : cov(dd29[19:0]);
    amark28 <= amark27; amark29 <= amark28; amark30 <= amark29;
end

// hand alphas (T11) and the shadow alpha (T12, then with the face's at T24)
reg  [8:0]  ah0_11 = 0, ah1_11 = 0, ah2_11 = 0;
reg  [6:0]  sh11 = 0;
reg  [8:0]  ash12 = 0;
wire [6:0]  shm01 = (hs0 > hs1) ? hs0 : hs1;
wire [12:0] ash_m = sh11 * 6'd51;
always @(posedge clk) begin
    ah0_11 <= show_hands ? cov(hd0) : 9'd0;
    ah1_11 <= show_hands ? cov(hd1) : 9'd0;
    ah2_11 <= show_hands ? cov(hd2) : 9'd0;
    sh11   <= show_hands ? ((shm01 > hs2) ? shm01 : hs2) : 7'd0;
    ash12  <= {2'b00, ash_m[12:6]};
end
wire [8:0]  ash22;
w7_dly #(.W(9), .N(10)) ash_d (.clk(clk), .d(ash12), .q(ash22));
reg  [17:0] ashm23 = 0;
reg  [8:0]  ash24 = 0;
always @(posedge clk) begin
    ashm23 <= ash22 * aface22;
    ash24  <= ashm23[16:8];
end

// ---------------------------------------------------------------- T31..T57: the blend chain
wire [23:0] c31, c33, c35, c37, c39, c41, c43, c45, c47, c49, c51, c53, c55, c57;
wire [8:0]  ads31, abz33, aedge35, ain37, aface39, ash45, ah0_47, ah1_49, ah2_51, acap53, ta55;
wire [23:0] bez33, face39, capc53, tcol55;
wire [2:0]  tci55;

w7_dly #(.W(24), .N(27)) base_d  (.clk(clk), .d(base4),   .q(c31));
w7_dly #(.W(9),  .N(6))  ads_d   (.clk(clk), .d(ads25),   .q(ads31));
w7_dly #(.W(9),  .N(11)) abz_d   (.clk(clk), .d(abz22),   .q(abz33));
w7_dly #(.W(24), .N(6))  bez_d   (.clk(clk), .d(bez27),   .q(bez33));
w7_dly #(.W(9),  .N(11)) aedge_d (.clk(clk), .d(aedge24), .q(aedge35));
w7_dly #(.W(9),  .N(15)) ain_d   (.clk(clk), .d(ain22),   .q(ain37));
w7_dly #(.W(9),  .N(17)) aface_d (.clk(clk), .d(aface22), .q(aface39));
w7_dly #(.W(24), .N(12)) face_d  (.clk(clk), .d(face27),  .q(face39));
w7_dly #(.W(9),  .N(21)) ash2_d  (.clk(clk), .d(ash24),   .q(ash45));
w7_dly #(.W(9),  .N(36)) ah0_d   (.clk(clk), .d(ah0_11),  .q(ah0_47));
w7_dly #(.W(9),  .N(38)) ah1_d   (.clk(clk), .d(ah1_11),  .q(ah1_49));
w7_dly #(.W(9),  .N(40)) ah2_d   (.clk(clk), .d(ah2_11),  .q(ah2_51));
w7_dly #(.W(9),  .N(31)) acap_d  (.clk(clk), .d(acap22),  .q(acap53));
w7_dly #(.W(24), .N(42)) capc_d  (.clk(clk), .d(capc_11), .q(capc53));
w7_dly #(.W(9),  .N(52)) ta_d    (.clk(clk), .d(ta3),     .q(ta55));
w7_dly #(.W(3),  .N(52)) tci_d   (.clk(clk), .d(tci3),    .q(tci55));
assign tcol55 = tpal(tci55);

wire [8:0] adot41, amark43;
w7_dly #(.W(9), .N(11)) adot_d  (.clk(clk), .d(adot30),  .q(adot41));
w7_dly #(.W(9), .N(13)) amark_d (.clk(clk), .d(amark30), .q(amark43));

w7_blend b1_u  (.clk(clk), .c(c31), .col(SHADOW),  .a(ads31),   .q(c33));
w7_blend b2_u  (.clk(clk), .c(c33), .col(bez33),   .a(abz33),   .q(c35));
w7_blend b3_u  (.clk(clk), .c(c35), .col(BZ_EDGE), .a(aedge35), .q(c37));
w7_blend b4_u  (.clk(clk), .c(c37), .col(BZ_IN),   .a(ain37),   .q(c39));
w7_blend b5_u  (.clk(clk), .c(c39), .col(face39),  .a(aface39), .q(c41));
w7_blend b6_u  (.clk(clk), .c(c41), .col(DOT),     .a(adot41),  .q(c43));
w7_blend b7_u  (.clk(clk), .c(c43), .col(MARK),    .a(amark43), .q(c45));
w7_blend b8_u  (.clk(clk), .c(c45), .col(SHADOW),  .a(ash45),   .q(c47));
w7_blend b9_u  (.clk(clk), .c(c47), .col(HAND),    .a(ah0_47),  .q(c49));
w7_blend b10_u (.clk(clk), .c(c49), .col(HAND),    .a(ah1_49),  .q(c51));
w7_blend b11_u (.clk(clk), .c(c51), .col(SEC),     .a(ah2_51),  .q(c53));
w7_blend b12_u (.clk(clk), .c(c53), .col(capc53),  .a(acap53),  .q(c55));
w7_blend b13_u (.clk(clk), .c(c55), .col(tcol55),  .a(ta55),    .q(c57));

w7_dly #(.W(1),  .N(57)) v_d (.clk(clk), .d(v0), .q(out_v));
w7_dly #(.W(19), .N(57)) a_d (.clk(clk), .d(a0), .q(out_a));
assign out_rgb = c57;

endmodule

// ============================================================================
// w7_blend -- q = c + (((col - c) * a) >>> 8) per 8-bit channel, a = 0..256,
// two clocks.
// ============================================================================
module w7_blend (
    input  wire        clk,
    input  wire [23:0] c,
    input  wire [23:0] col,
    input  wire [8:0]  a,
    output reg  [23:0] q = 24'd0
);
reg  signed [9:0]  dr = 0, dg = 0, db = 0;
reg  [23:0]        c1 = 24'd0;
reg  signed [9:0]  a1 = 0;
wire signed [19:0] pr = dr * a1, pg = dg * a1, pb = db * a1;
wire signed [11:0] nr = $signed({4'd0, c1[23:16]}) + (pr >>> 8);
wire signed [11:0] ng = $signed({4'd0, c1[15:8]})  + (pg >>> 8);
wire signed [11:0] nb = $signed({4'd0, c1[7:0]})   + (pb >>> 8);
always @(posedge clk) begin
    dr <= $signed({2'd0, col[23:16]}) - $signed({2'd0, c[23:16]});
    dg <= $signed({2'd0, col[15:8]})  - $signed({2'd0, c[15:8]});
    db <= $signed({2'd0, col[7:0]})   - $signed({2'd0, c[7:0]});
    c1 <= c;
    a1 <= {1'b0, a};
    q  <= {nr[7:0], ng[7:0], nb[7:0]};
end
endmodule

// ============================================================================
// w7_dly -- N-clock delay line (shift register).
// ============================================================================
module w7_dly #(
    parameter W = 1,
    parameter N = 1
)(
    input  wire         clk,
    input  wire [W-1:0] d,
    output wire [W-1:0] q
);
reg [W-1:0] r [0:N-1];
integer i;
always @(posedge clk) begin
    r[0] <= d;
    for (i = 1; i < N; i = i + 1) r[i] <= r[i - 1];
end
assign q = r[N - 1];
endmodule

// ============================================================================
// w7_cordic -- vectoring CORDIC, 17 clocks: magnitude of (x_in, y_in) in the
// input's units (Q.6) after the 1/K scale, and atan2(y_in, x_in) as 0..61439
// (a full turn = 61440, one minute of the dial = 1024).
// ============================================================================
module w7_cordic (
    input  wire               clk,
    input  wire signed [19:0] x_in,
    input  wire signed [19:0] y_in,
    output reg  [16:0]        r = 17'd0,
    output reg  [15:0]        z = 16'd0
);
reg  signed [19:0] x0 = 0, y0 = 0;
reg  signed [16:0] z0 = 0;
always @(posedge clk) begin                     // into the right half-plane
    x0 <= (x_in < 0) ? -x_in : x_in;
    y0 <= (x_in < 0) ? -y_in : y_in;
    z0 <= (x_in < 0) ? 17'sd30720 : 17'sd0;
end

// 14 rotations by atan(2^-SH): A = round(atan(2^-SH) / 2pi x 61440)
wire signed [19:0] x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14;
wire signed [19:0] y1, y2, y3, y4, y5, y6, y7, y8, y9, y10, y11, y12, y13, y14;
wire signed [16:0] z1, z2, z3, z4, z5, z6, z7, z8, z9, z10, z11, z12, z13, z14;
w7_cstep #(.SH(0),  .A(7680)) s0  (.clk(clk), .xi(x0),  .yi(y0),  .zi(z0),  .xo(x1),  .yo(y1),  .zo(z1));
w7_cstep #(.SH(1),  .A(4534)) s1  (.clk(clk), .xi(x1),  .yi(y1),  .zi(z1),  .xo(x2),  .yo(y2),  .zo(z2));
w7_cstep #(.SH(2),  .A(2396)) s2  (.clk(clk), .xi(x2),  .yi(y2),  .zi(z2),  .xo(x3),  .yo(y3),  .zo(z3));
w7_cstep #(.SH(3),  .A(1216)) s3  (.clk(clk), .xi(x3),  .yi(y3),  .zi(z3),  .xo(x4),  .yo(y4),  .zo(z4));
w7_cstep #(.SH(4),  .A(610))  s4  (.clk(clk), .xi(x4),  .yi(y4),  .zi(z4),  .xo(x5),  .yo(y5),  .zo(z5));
w7_cstep #(.SH(5),  .A(305))  s5  (.clk(clk), .xi(x5),  .yi(y5),  .zi(z5),  .xo(x6),  .yo(y6),  .zo(z6));
w7_cstep #(.SH(6),  .A(153))  s6  (.clk(clk), .xi(x6),  .yi(y6),  .zi(z6),  .xo(x7),  .yo(y7),  .zo(z7));
w7_cstep #(.SH(7),  .A(76))   s7  (.clk(clk), .xi(x7),  .yi(y7),  .zi(z7),  .xo(x8),  .yo(y8),  .zo(z8));
w7_cstep #(.SH(8),  .A(38))   s8  (.clk(clk), .xi(x8),  .yi(y8),  .zi(z8),  .xo(x9),  .yo(y9),  .zo(z9));
w7_cstep #(.SH(9),  .A(19))   s9  (.clk(clk), .xi(x9),  .yi(y9),  .zi(z9),  .xo(x10), .yo(y10), .zo(z10));
w7_cstep #(.SH(10), .A(10))   s10 (.clk(clk), .xi(x10), .yi(y10), .zi(z10), .xo(x11), .yo(y11), .zo(z11));
w7_cstep #(.SH(11), .A(5))    s11 (.clk(clk), .xi(x11), .yi(y11), .zi(z11), .xo(x12), .yo(y12), .zo(z12));
w7_cstep #(.SH(12), .A(2))    s12 (.clk(clk), .xi(x12), .yi(y12), .zi(z12), .xo(x13), .yo(y13), .zo(z13));
w7_cstep #(.SH(13), .A(1))    s13 (.clk(clk), .xi(x13), .yi(y13), .zi(z13), .xo(x14), .yo(y14), .zo(z14));

reg signed [36:0] m = 0;
reg signed [16:0] z15 = 0;
always @(posedge clk) begin
    m   <= $signed(x14[17:0]) * $signed(18'sd39797);
    z15 <= z14;
    r   <= m[32:16];
    z   <= (z15 < 0) ? z15 + 17'sd61440 : z15;
end
endmodule

// ============================================================================
// w7_cstep -- one CORDIC rotation: towards y = 0 by atan(2^-SH) = A
// ============================================================================
module w7_cstep #(
    parameter integer SH = 0,
    parameter integer A  = 0
)(
    input  wire               clk,
    input  wire signed [19:0] xi,
    input  wire signed [19:0] yi,
    input  wire signed [16:0] zi,
    output reg  signed [19:0] xo = 0,
    output reg  signed [19:0] yo = 0,
    output reg  signed [16:0] zo = 0
);
wire signed [19:0] xs = xi >>> SH;
wire signed [19:0] ys = yi >>> SH;
always @(posedge clk)
    if (yi >= 0) begin
        xo <= xi + ys; yo <= yi - xs; zo <= zi + A;
    end else begin
        xo <= xi - ys; yo <= yi + xs; zo <= zi - A;
    end
endmodule

// ============================================================================
// w7_hand -- one hand: its signed distance d (Q.6) and its shadow's coverage
// (0..64, a 3-pixel ramp), 8 clocks after X, Y. The hand runs from -T to L
// along (sn, -cs); its half-width is HW0 at the centre, + SL (Q.16) a unit
// of length. The shadow is the hand moved by (du, dv) in the hand's frame.
// ============================================================================
module w7_hand #(
    parameter L   = 5325,
    parameter T   = 0,
    parameter HW0 = 218,
    parameter SL  = 0
)(
    input  wire               clk,
    input  wire signed [17:0] X,
    input  wire signed [17:0] Y,
    input  wire [15:0]        sn,
    input  wire [15:0]        cs,
    input  wire [15:0]        du,
    input  wire [15:0]        dv,
    output reg  signed [17:0] d = 0,
    output reg  [6:0]         sh = 7'd0
);
reg  signed [33:0] p1 = 0, p2 = 0, p3 = 0, p4 = 0;
reg  signed [19:0] u5 = 0, v5 = 0;
reg  signed [19:0] us6 = 0, vs6 = 0, av6 = 0, avs6 = 0, de6 = 0, des6 = 0;
reg  signed [14:0] uc6 = 0, ucs6 = 0;
reg  signed [31:0] m7 = 0, ms7 = 0;
reg  signed [19:0] av7 = 0, avs7 = 0, de7 = 0, des7 = 0;
reg  signed [19:0] dm8 = 0, ds8 = 0;
reg  signed [19:0] dm9 = 0;
reg  signed [27:0] shm9 = 0;
wire signed [34:0] us_raw = p1 - p2, vs_raw = p3 + p4;
wire signed [19:0] us5 = u5 - $signed(du), vs5 = v5 - $signed(dv);
wire signed [19:0] hw7  = HW0 + (m7 >>> 16);
wire signed [19:0] hws7 = HW0 + (ms7 >>> 16);
wire signed [27:0] shs = shm9 >>> 8;

function signed [14:0] uclip(input signed [19:0] u);
    uclip = (u < 0) ? 15'sd0 : (u > L) ? L : u[14:0];
endfunction
function signed [19:0] smax(input signed [19:0] a, input signed [19:0] b);
    smax = (a > b) ? a : b;
endfunction

always @(posedge clk) begin
    p1 <= X * $signed(sn);                     // T4
    p2 <= Y * $signed(cs);
    p3 <= X * $signed(cs);
    p4 <= Y * $signed(sn);
    u5 <= us_raw >>> 15;                       // T5: along the hand
    v5 <= vs_raw >>> 15;                       //     across it
    us6  <= us5;                               // T6
    vs6  <= vs5;
    uc6  <= uclip(u5);
    ucs6 <= uclip(us5);
    av6  <= (v5 < 0) ? -v5 : v5;
    avs6 <= (vs5 < 0) ? -vs5 : vs5;
    de6  <= smax(u5 - L, -u5 - T);
    des6 <= smax(us5 - L, -us5 - T);
    m7   <= uc6 * $signed(SL);                 // T7: taper
    ms7  <= ucs6 * $signed(SL);
    av7 <= av6; avs7 <= avs6; de7 <= de6; des7 <= des6;
    dm8 <= smax(av7 - hw7, de7);               // T8
    ds8 <= smax(avs7 - hws7, des7);
    dm9  <= dm8;                               // T9
    shm9 <= ds8 * $signed(8'sd85);
    d  <= (dm9 > 20'sd131071) ? 18'sd131071 : (dm9 < -20'sd131072) ? -18'sd131072 : dm9[17:0];  // T10
    sh <= ((shs > 32) || (shs < -32)) ? ((shs > 32) ? 7'd0 : 7'd64) : 7'd32 - shs[6:0];
end
endmodule

`default_nettype wire
