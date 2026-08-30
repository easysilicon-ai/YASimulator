// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2012 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  parameter PAR = 3;

  wire [31:0] o1a, o1b;
  wire [31:0] ogen[4];
  wire [31:0] oconst[4];

  m1 #(0) m1a (.o(o1a));
  m1 #(1) m1b (.o(o1b));

  generate
    for (genvar i = 0; i < 4; ++i) begin : gen_blk
      m2 #(.PAR2(100 + i)) m2 (.o(ogen[i]));
      defparam gen_blk[i].m2.PAR2 = 10 + i;
    end
    for (genvar j = 0; j < 4; ++j) begin : const_blk
      m2 #(.PAR2(20 + j)) m2 (.o(oconst[j]));
    end
  endgenerate
  defparam const_blk[2].m2.PAR2 = 55;

  always @(posedge clk) begin
    if (o1a != 8) $stop;
    if (o1b != 4) $stop;
    if (ogen[0] != 10 || ogen[1] != 11 || ogen[2] != 12 || ogen[3] != 13) $stop;
    if (oconst[0] != 20 || oconst[1] != 21 || oconst[2] != 55 || oconst[3] != 23) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

module m1 (
    output wire [31:0] o
);
  parameter W = 0;
  generate
    if (W == 0) begin
      m2 m2 (.o(o));
      defparam m2.PAR2 = 8;
    end
    else begin
      m2 m2 (.o(o));
      defparam m2.PAR2 = 4;
    end
  endgenerate
endmodule

module m2 (
    output wire [31:0] o
);
  parameter PAR2 = 10;
  assign o = PAR2;
endmodule
