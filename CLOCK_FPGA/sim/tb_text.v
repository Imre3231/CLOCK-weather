`timescale 1ns/1ps
`default_nettype none
// tb_text -- w7_text against the model's canvas (gen_text.py: pre.hex, ins.hex, post.hex)
module tb_text;
reg clk = 1'b0;
always #10 clk = ~clk;

reg [7:0] cv  [0:65535];
reg [7:0] exp_[0:65535];
reg [7:0] ins [0:15];
reg [8*256-1:0] dir;
initial begin
    if (!$value$plusargs("dir=%s", dir)) dir = "v_text/full0";
    $readmemh({dir, "/pre.hex"}, cv);
    $readmemh({dir, "/post.hex"}, exp_);
    $readmemh({dir, "/ins.hex"}, ins);
end

reg         start = 1'b0;
wire        busy, cv_we;
wire [15:0] cv_a;
wire [7:0]  cv_d;
reg  [7:0]  cv_q = 8'd0;
always @(posedge clk) begin
    if (cv_we) cv[cv_a] <= cv_d;
    cv_q <= cv[cv_a];
end

w7_text dut (
    .clk(clk), .start(start), .cal(ins[0][0]), .fset(ins[1][0]), .have_t(ins[2][0]), .post_fail(ins[3][0]),
    .hour12(ins[4][0]), .monday(ins[5][0]), .hu(ins[15][0]), .hour(ins[6][4:0]), .minute(ins[7][5:0]),
    .second(ins[8][5:0]),
    .day(ins[9][4:0]), .month(ins[10][3:0]), .year(ins[11][6:0]), .lead(ins[12][2:0]), .mdays(ins[13][4:0]),
    .pdays(ins[14][4:0]), .busy(busy), .cv_a(cv_a), .cv_we(cv_we), .cv_d(cv_d), .cv_q(cv_q));

integer i, bad = 0, t0;
initial begin
    repeat (4) @(posedge clk);
    start <= 1'b1; @(posedge clk); start <= 1'b0;
    t0 = $time;
    @(posedge clk);
    while (busy) @(posedge clk);
    repeat (2) @(posedge clk);
    for (i = 0; i < 65536; i = i + 1)
        if (cv[i] !== exp_[i]) begin
            bad = bad + 1;
            if (bad <= 8) $display("  %0s: canvas[%04h] (x %0d, y %0d): got %02h, want %02h",
                                   dir, i, i % 256, i / 256, cv[i], exp_[i]);
        end
    $display("%0s: %0d clocks, %0d wrong", dir, ($time - t0) / 20, bad);
    $finish;
end
endmodule
`default_nettype wire
