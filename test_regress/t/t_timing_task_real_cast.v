// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  real cumulative = 1.75;
  real real_clk_time;
  time clk_time;

  task calculate_clk_time(output time result);
    result = int'(cumulative) * 1ns;
  endtask

  initial begin
    calculate_clk_time(clk_time);
    `checkd(clk_time, 64'd2000);
    calculate_clk_time(real_clk_time);
    if (real_clk_time != 2000.0) `stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
