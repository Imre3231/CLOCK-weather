`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// CLOCK -- a Windows 7 style clock, 640 x 480, 24-bit, anti-aliased: the dial
// in the middle, the digital time below it, the month calendar on the left
// (English or Hungarian); 4:3 or 16:9 (drawn 3/4 wide). The PIC32 sends the
// time once a second over the SPI byte stream (clock_link.c); the frame is
// drawn into SDRAM at word address 0 (one pixel a word, {8'h00, R, G, B}),
// only the parts that change. The PIC's rectangle packets put its own pixels
// (weather, forecast pages) into the same frame.
//   SPI bytes -> async_fifo -> w7_rx -> w7_ctrl -> w7_text (text canvas)
//                                              -> w7_out -> w7_pix -> w7_out -> SDRAM WR port
//                                    -> rectangle pixels ----------> w7_out
// Same parameters and ports as GFX3D_TOP: a drop-in replacement. The DMA port
// is not used.
// ============================================================================
module CLOCK #(
    parameter CLK_FREQ_HZ       = 50_000_000,
    parameter FIFO_ADDR_BITS    = 8,
    parameter FIFO_AFULL_MARGIN = 128,
    parameter FIFO_AFULL_HYST   = 1,
    parameter FIFO_LATENCY      = 2
)(
    input  wire        clk,
    input  wire [7:0]  data_in,
    input  wire        data_wr,
    output wire        dreq,
    output wire        WR,
    output wire [22:0] WrAddr,
    output wire [31:0] WrData,
    input  wire        WrFull,
    input  wire        WrIdle,
    output wire        DmaReq,
    output wire [22:0] DmaAddr,
    output wire [8:0]  DmaLen,
    input  wire        DmaRdy,
    input  wire [31:0] DmaData,
    input  wire        DmaValid,
    input  wire [3:0]  CAL_LAT,
    input  wire [4:0]  POST_FAIL,
    input  wire        WR_LOST
);

assign DmaReq  = 1'b0;
assign DmaAddr = 23'd0;
assign DmaLen  = 9'd0;

// ---------------------------------------------------------------- reset, SDRAM ready
reg [31:0] rst_cnt   = 32'd0;
reg        rst       = 1'b1;
reg        sd_ok     = 1'b0;                   // SDRAM calibrated and tested
reg        post_fail = 1'b0;

always @(posedge clk) begin
    if (rst_cnt < CLK_FREQ_HZ / 10) rst_cnt <= rst_cnt + 1'b1;
    rst <= (rst_cnt < CLK_FREQ_HZ / 10);
    if (rst) sd_ok <= 1'b0;
    else if (!sd_ok && DmaRdy) begin sd_ok <= 1'b1; post_fail <= (POST_FAIL != 5'd0); end
end

// ---------------------------------------------------------------- input FIFO, as GFX3D_TOP
wire [7:0] fifo_out;
wire       fifo_empty, fifo_rd_afull;
wire       rx_hold;                            // a rectangle's pixels must wait
wire       fifo_rd = ~fifo_empty & ~rst & ~rx_hold;    // a byte FIFO_LATENCY clocks later
reg  [FIFO_LATENCY-1:0] rdp = {FIFO_LATENCY{1'b0}};

assign dreq = ~fifo_rd_afull;

async_fifo #(
    .WIDTH           (8),
    .ADDR_BITS       (FIFO_ADDR_BITS),
    .AFULL_MARGIN    (FIFO_AFULL_MARGIN),
    .AFULL_HYSTERESIS(FIFO_AFULL_HYST)
) fifo_u (
    .wr_clk  (data_wr),
    .wr_rst  (rst),
    .wr_en   (1'b1),
    .din     (data_in),
    .full    (),
    .rd_clk  (clk),
    .rd_rst  (rst),
    .rd_en   (fifo_rd),
    .dout    (fifo_out),
    .empty   (fifo_empty),
    .level   (),
    .rd_level(),
    .rd_afull(fifo_rd_afull)
);

always @(posedge clk) rdp <= {rdp[FIFO_LATENCY-2:0], fifo_rd};

// ---------------------------------------------------------------- packets
wire        pkt_v, px_ok, out_room, bl_v;
wire [4:0]  p_flags;
wire [3:0]  p_month;
wire [4:0]  p_hour, p_day, p_mdays, p_pdays;
wire [5:0]  p_minute, p_second;
wire [6:0]  p_year;
wire [2:0]  p_weekday, p_lead;
wire [18:0] bl_a;
wire [23:0] bl_rgb;

w7_rx #(.T_ABORT(CLK_FREQ_HZ / 10)) rx_u (
    .clk(clk), .rst(rst), .bv(rdp[FIFO_LATENCY-1]), .b(fifo_out),
    .pkt_v(pkt_v), .flags(p_flags), .hour(p_hour), .minute(p_minute), .second(p_second), .day(p_day),
    .month(p_month), .year(p_year), .weekday(p_weekday), .lead(p_lead), .mdays(p_mdays), .pdays(p_pdays),
    .px_ok(px_ok && out_room), .hold(rx_hold), .px_v(bl_v), .px_a(bl_a), .px_rgb(bl_rgb), .dp());

// ---------------------------------------------------------------- frames
wire          have_t, tx_start, tx_cal, tx_busy, rc_go, rc_stop, rc_busy, out_idle;
wire [4:0]    flags;
wire [3:0]    month;
wire [4:0]    hour, day, mdays, pdays;
wire [5:0]    minute, second;
wire [6:0]    year;
wire [2:0]    lead;
wire [9:0]    cxf, ax, bx, rule_x0, rule_x1, box_x0, box_x1, rc_x0, rc_x1;
wire [8:0]    ay, rule_y, box_y0, box_y1, rc_y0, rc_y1;
wire [191:0]  hv;

w7_ctrl ctrl_u (
    .clk(clk), .rst(rst), .sd_ok(sd_ok),
    .pkt_v(pkt_v), .p_flags(p_flags), .p_hour(p_hour), .p_minute(p_minute), .p_second(p_second),
    .p_day(p_day), .p_month(p_month), .p_year(p_year), .p_weekday(p_weekday), .p_lead(p_lead),
    .p_mdays(p_mdays), .p_pdays(p_pdays),
    .have_t(have_t), .flags(flags), .hour(hour), .minute(minute), .second(second), .day(day),
    .month(month), .year(year), .lead(lead), .mdays(mdays), .pdays(pdays),
    .tx_start(tx_start), .tx_cal(tx_cal), .tx_busy(tx_busy),
    .cxf(cxf), .ax(ax), .ay(ay), .bx(bx), .rule_x0(rule_x0), .rule_x1(rule_x1), .rule_y(rule_y),
    .box_x0(box_x0), .box_x1(box_x1), .box_y0(box_y0), .box_y1(box_y1), .hv(hv),
    .rc_go(rc_go), .rc_stop(rc_stop), .rc_x0(rc_x0), .rc_x1(rc_x1), .rc_y0(rc_y0), .rc_y1(rc_y1),
    .rc_busy(rc_busy), .out_idle(out_idle), .frame_busy(), .px_ok(px_ok));

// ---------------------------------------------------------------- text canvas
wire [15:0] ca_a, cb_a;
wire        ca_we;
wire [7:0]  ca_d, ca_q, cb_q;

w7_text text_u (
    .clk(clk), .start(tx_start), .cal(tx_cal), .fset(flags[1]), .have_t(have_t), .post_fail(post_fail),
    .hour12(flags[2]), .monday(flags[3]), .hu(flags[4]), .hour(hour), .minute(minute), .second(second), .day(day),
    .month(month), .year(year), .lead(lead), .mdays(mdays), .pdays(pdays),
    .busy(tx_busy), .cv_a(ca_a), .cv_we(ca_we), .cv_d(ca_d), .cv_q(ca_q));

w7_canvas canvas_u (
    .clk(clk), .a_a(ca_a), .a_we(ca_we), .a_d(ca_d), .a_q(ca_q), .b_a(cb_a), .b_q(cb_q));

// ---------------------------------------------------------------- pixels
wire        px_v, pp_v;
wire [9:0]  px_x;
wire [8:0]  px_y;
wire [18:0] px_a, pp_a;
wire [23:0] pp_rgb;

w7_out out_u (
    .clk(clk), .go(rc_go), .stop(rc_stop), .x0(rc_x0), .x1(rc_x1), .y0(rc_y0), .y1(rc_y1),
    .busy(rc_busy), .idle(out_idle),
    .px_v(px_v), .px_x(px_x), .px_y(px_y), .px_a(px_a), .pp_v(pp_v), .pp_a(pp_a), .pp_rgb(pp_rgb),
    .bl_v(bl_v), .bl_a(bl_a), .bl_rgb(bl_rgb), .room(out_room),
    .WR(WR), .WrAddr(WrAddr), .WrData(WrData), .WrFull(WrFull));

w7_pix pix_u (
    .clk(clk), .in_v(px_v), .in_x(px_x), .in_y(px_y), .in_a(px_a),
    .wide(flags[1]), .show_hands(have_t), .show_cal(have_t), .cxf(cxf), .ax(ax), .ay(ay), .bx(bx),
    .rule_x0(rule_x0), .rule_x1(rule_x1), .rule_y(rule_y),
    .box_x0(box_x0), .box_x1(box_x1), .box_y0(box_y0), .box_y1(box_y1), .hv(hv),
    .cv_a(cb_a), .cv_q(cb_q), .out_v(pp_v), .out_a(pp_a), .out_rgb(pp_rgb));

endmodule

`default_nettype wire
