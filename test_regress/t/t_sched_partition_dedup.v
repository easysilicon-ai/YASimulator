// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk,
    input logic [7:0] in
);

  logic [7:0] acc = 0;
  logic [7:0] out;

  always_comb begin
    if (in[0]) $write("%x%x%x%x%x%x%x%x\n", in, in, in, in, in, in, in, in);
    out = in;
  end

  always_ff @(posedge clk) begin
    acc <= in;
    if (in[0]) acc <= acc + in;
  end

  initial begin
    #1;
    `checkh(out, 8'h00);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
