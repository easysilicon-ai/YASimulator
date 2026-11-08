// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2012 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  parameter PAR = 3;
  defparam PAR = 5;

  wire [31:0] olocal;
  mlocal #(.P(3)) mlocal_inst (.out(olocal));

  always @(posedge clk) begin
    if (PAR != 5) $stop;
    if (olocal != 5) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

module mlocal #(
    parameter P = 1
) (
    output wire [31:0] out
);
  defparam P = 5;
  assign out = P;
endmodule
