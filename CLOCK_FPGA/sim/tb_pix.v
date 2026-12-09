`timescale 1ns/1ps
`default_nettype none
// tb_pix -- w7_pix against the model: every pixel of a 640 x 480 frame, one a clock.
//   vectors: python3 gen_pix.py DIR WIDE  (consts.hex, canvas.hex, expect.hex)
module tb_pix;
reg clk = 1'b0;
always #10 clk = ~clk;

reg [15:0] k  [0:25];
reg [7:0]  cv [0:65535];
reg [23:0] ex [0:307199];
reg [8*256-1:0] dir;
initial begin
    if (!$value$plusargs("dir=%s", dir)) dir = "v_pix43";
    $readmemh({dir, "/consts.hex"}, k);
    $readmemh({dir, "/canvas.hex"}, cv);
    $readmemh({dir, "/expect.hex"}, ex);
end

reg         in_v = 1'b0;
reg  [9:0]  in_x = 10'd0;
reg  [8:0]  in_y = 9'd0;
reg  [18:0] in_a = 19'd0;
wire [15:0] cv_a;
reg  [7:0]  cv_q = 8'd0;
wire        out_v;
wire [18:0] out_a;
wire [23:0] out_rgb;
always @(posedge clk) cv_q <= cv[cv_a];

w7_pix dut (
    .clk(clk), .in_v(in_v), .in_x(in_x), .in_y(in_y), .in_a(in_a),
    .wide(k[0][0]), .show_hands(k[1][0]), .show_cal(k[2][0]), .cxf(k[3][9:0]), .ax(k[4][9:0]),
    .ay(k[5][8:0]), .bx(k[6][9:0]), .rule_x0(k[7][9:0]), .rule_x1(k[8][9:0]), .rule_y(k[9][8:0]),
    .box_x0(k[10][9:0]), .box_x1(k[11][9:0]), .box_y0(k[12][8:0]), .box_y1(k[13][8:0]),
    .hv({k[25], k[24], k[23], k[22], k[21], k[20], k[19], k[18], k[17], k[16], k[15], k[14]}),
    .cv_a(cv_a), .cv_q(cv_q), .out_v(out_v), .out_a(out_a), .out_rgb(out_rgb));

integer n = 0, bad = 0, x, y;
always @(posedge clk)
    if (out_v) begin
        n = n + 1;
        if (out_rgb !== ex[out_a]) begin
            bad = bad + 1;
            if (bad <= 12) $display("pixel (%0d, %0d): got %06h, want %06h",
                                    out_a % 640, out_a / 640, out_rgb, ex[out_a]);
        end
    end

initial begin
    repeat (4) @(posedge clk);
    for (y = 0; y < 480; y = y + 1)
        for (x = 0; x < 640; x = x + 1) begin
            in_v <= 1'b1; in_x <= x; in_y <= y; in_a <= y * 640 + x;
            @(posedge clk);
        end
    in_v <= 1'b0;
    repeat (80) @(posedge clk);
    $display("%0s: %0d pixels, %0d wrong", dir, n, bad);
    $finish;
end
endmodule
`default_nettype wire
