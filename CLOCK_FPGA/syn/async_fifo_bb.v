(* blackbox *)
module async_fifo #(parameter WIDTH = 8, ADDR_BITS = 8, AFULL_MARGIN = 128, AFULL_HYSTERESIS = 1)(
    input wire wr_clk, input wire wr_rst, input wire wr_en, input wire [WIDTH-1:0] din, output wire full,
    input wire rd_clk, input wire rd_rst, input wire rd_en, output wire [WIDTH-1:0] dout, output wire empty,
    output wire [ADDR_BITS:0] level, output wire [ADDR_BITS:0] rd_level, output wire rd_afull);
endmodule
