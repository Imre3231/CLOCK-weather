`timescale 1ns/1ps
`default_nettype none
// tb_clock -- CLOCK wired as in the schematic: SDRAM_ctrl, the SDRAM model, DVI_TOP's frame-buffer
// reads (RdClk 25 MHz) and the PIC32's packets (gen_sys.py) in steps. After each step, once all is
// idle, every pixel of the frame in the SDRAM model is compared with the model's frame.
//   +dir=v_sys    vectors: steps.hex {bytes low, bytes high, compare, us between packets}, pkts.hex,
//                 exp_<step>.hex
//   +dump         write each compared frame to <dir>/got_<step>.hex (also written on a mismatch)
//   +fail         CLOCK sees a failed SDRAM test (POST_FAIL != 0)
module tb_clock;

reg clk = 1'b0, pix_clk = 1'b0;
always #10 clk = ~clk;                                  // 50 MHz
initial #7 forever #20 pix_clk = ~pix_clk;              // 25 MHz, DVI_TOP's pixel clock

// ---------------------------------------------------------------- DVI_TOP's frame-buffer addressing
integer    hx = 0, vy = 0;
reg [22:0] fb_addr = 23'd307200;
wire       h_act = (hx >= 144) && (hx < 784), v_act = (vy >= 35) && (vy < 515);
wire [9:0] hcs = h_act ? hx - 144 : (hx < 144) ? 10'd0 : 10'd640;
wire [9:0] vcs = v_act ? vy - 35  : (vy < 35)  ? 10'd0 : 10'd480;
always @(posedge pix_clk) begin
    hx <= (hx == 799) ? 0 : hx + 1;
    if (hx == 799) vy <= (vy == 524) ? 0 : vy + 1;
    fb_addr <= (hcs < 640 && vcs < 480) ? vcs * 640 + hcs : 23'd307200;
end

// ---------------------------------------------------------------- the design and the SDRAM
wire        WR, WrFull, WrIdle, DmaReq, DmaRdy, DmaValid, WR_LOST, dreq;
wire [22:0] WrAddr, DmaAddr;
wire [31:0] WrData, DmaData, RdData;
wire [8:0]  DmaLen;
wire [3:0]  CAL_LAT;
wire [4:0]  POST_FAIL;
wire        ras_n, cas_n, we_n;
wire [12:0] a;
wire [31:0] dq;
reg  [7:0]  data_in = 8'd0;
reg         data_wr = 1'b0;
reg         fail = 1'b0;

CLOCK #(.CLK_FREQ_HZ(200_000)) dut (
    .clk(clk), .data_in(data_in), .data_wr(data_wr), .dreq(dreq),
    .WR(WR), .WrAddr(WrAddr), .WrData(WrData), .WrFull(WrFull), .WrIdle(WrIdle),
    .DmaReq(DmaReq), .DmaAddr(DmaAddr), .DmaLen(DmaLen), .DmaRdy(DmaRdy), .DmaData(DmaData),
    .DmaValid(DmaValid), .CAL_LAT(CAL_LAT), .POST_FAIL(POST_FAIL | {4'd0, fail}), .WR_LOST(WR_LOST));

SDRAM_ctrl #(.ADDR_W(21), .T_INIT(200)) mem_ctl (
    .clk(clk), .RdClk(pix_clk), .RdReq(1'b0), .RdAddr(fb_addr[20:0]), .RdData(RdData),
    .WR(WR), .WrAddr(WrAddr[20:0]), .WrData(WrData), .SDRAM_BUSY(),
    .SDRAM_WEn(we_n), .SDRAM_CASn(cas_n), .SDRAM_RASn(ras_n), .SDRAM_A(a), .SDRAM_DQ(dq),
    .RdRdy(), .WrAck(), .WrFull(WrFull), .CAL_LAT(CAL_LAT), .POST_FAIL(POST_FAIL),
    .WR_LOST(WR_LOST), .WrIdle(WrIdle), .DmaReq(DmaReq), .DmaAddr(DmaAddr[20:0]), .DmaLen(DmaLen),
    .DmaRdy(DmaRdy), .DmaData(DmaData), .DmaValid(DmaValid));

sdram_model #(.ROW_W(11), .COL_W(10), .T_REF_MAX(3120)) mem_u (
    .clk(clk), .ras_n(ras_n), .cas_n(cas_n), .we_n(we_n), .a(a), .dq(dq));

// ---------------------------------------------------------------- vectors
reg [8*256-1:0] dir;
reg [7:0]       pk  [0:2097151];
reg [15:0]      stp [0:255];
reg [23:0]      ex  [0:307199];
integer         nst;
initial begin
    if (!$value$plusargs("dir=%s", dir)) dir = "v_sys";
    if ($test$plusargs("fail")) fail = 1'b1;
    for (nst = 0; nst < 256; nst = nst + 1) stp[nst] = 16'hFFFF;
    $readmemh({dir, "/steps.hex"}, stp);
    $readmemh({dir, "/pkts.hex"}, pk);
    for (nst = 0; nst < 64 && stp[4 * nst] != 16'hFFFF; nst = nst + 1) ;
end

// ---------------------------------------------------------------- idle: nothing received, pending or drawn
wire idle = (dut.ctrl_u.st == 4'd0) && !dut.ctrl_u.pend && dut.ctrl_u.booted && dut.fifo_empty &&
            (dut.rdp == 0) && (dut.rx_u.n == 4'd15) && !dut.rx_u.dp && !dut.rx_u.pw && dut.out_u.idle && WrIdle;

task wait_idle;
    integer run;
    begin
        repeat (400) @(posedge clk);                    // the last bytes cross the FIFO
        run = 0;
        while (run < 64) begin
            @(posedge clk);
            run = idle ? run + 1 : 0;
        end
    end
endtask

task send(input [7:0] v);                               // a byte, as the PIC: DREQ high, a gap after it
    begin
        while (!dreq) @(posedge clk);
        data_in = v;
        #10 data_wr = 1'b1;
        #10 data_wr = 1'b0;
        #80;
    end
endtask

// ---------------------------------------------------------------- frames drawn, for the report
integer frames = 0, words = 0;
reg     busy_d = 1'b0;
always @(posedge clk) begin
    busy_d <= dut.ctrl_u.frame_busy;
    if (busy_d && !dut.ctrl_u.frame_busy) frames = frames + 1;
    if (WR) words = words + 1;
end

// ---------------------------------------------------------------- run
integer s, i, nb, bi = 0, bad, total_bad = 0, checked = 0, w0, t0;
reg [8*64-1:0] fn;
initial begin
    wait (dut.sd_ok);
    $display("%0t ns: SDRAM ready, POST_FAIL %0d, CAL_LAT %0d", $time, POST_FAIL, CAL_LAT);
    for (s = 0; s < nst; s = s + 1) begin
        t0 = $time; w0 = words;
        nb = {stp[4 * s + 1], stp[4 * s]};
        for (i = 0; i < nb; i = i + 1) begin
            if (i != 0 && i % 17 == 0 && stp[4 * s + 3] != 16'd0) #(stp[4 * s + 3] * 1000);
            send(pk[bi]); bi = bi + 1;
        end
        wait_idle;
        bad = 0;
        if (stp[4 * s + 2] != 16'd0) begin
            $sformat(fn, "%0s/exp_%0d.hex", dir, s);
            $readmemh(fn, ex);
            for (i = 0; i < 307200; i = i + 1)
                if (mem_u.mem[i][23:0] !== ex[i]) begin
                    bad = bad + 1;
                    if (bad <= 6) $display("  step %0d: pixel (%0d, %0d): got %06h, want %06h",
                                           s, i % 640, i / 640, mem_u.mem[i][23:0], ex[i]);
                end
            checked = checked + 1;
            if (bad != 0 || $test$plusargs("dump")) begin
                $sformat(fn, "%0s/got_%0d.hex", dir, s);
                $writememh(fn, mem_u.mem, 0, 307199);
            end
        end
        total_bad = total_bad + bad;
        $display("step %0d: %0d bytes, %0d words written in %0d us%0s, %0d wrong pixels", s, nb,
                 words - w0, ($time - t0) / 1000, (stp[4 * s + 2] != 16'd0) ? "" : " (not compared)", bad);
    end
    $display("%0d steps, %0d frames compared, %0d drawn; write lost %0d; SDRAM model: %0d errors, %0d refreshes",
             nst, checked, frames, WR_LOST, mem_u.errors, mem_u.refs);
    $display("%s", (total_bad == 0 && checked > 0 && !WR_LOST && mem_u.errors == 0) ? "PASS" : "FAIL");
    $finish;
end
initial begin repeat (4) #1_000_000_000; $display("timeout"); $finish; end

endmodule
`default_nettype wire
