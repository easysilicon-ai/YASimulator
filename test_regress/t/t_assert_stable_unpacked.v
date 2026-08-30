// DESCRIPTION: Verilator: Test $stable on multidimensional unpacked arrays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
// verilog_format: on

module t;
  logic clk = 0;
  logic check_en = 0;
  logic expect_stable = 1;
  logic [6:0] array [3:1][0:1];

  always #1 clk = !clk;

  assert property (@(posedge clk) disable iff (!check_en)
                   $stable(array) == expect_stable)
    else `stop;

  initial begin
    array = '{default: '0};

    @(negedge clk);
    check_en = 1;
    expect_stable = 1;

    @(negedge clk);
    array[2][1] = 7'h35;
    expect_stable = 0;

    @(negedge clk);
    expect_stable = 1;

    @(negedge clk);
    array[3][0] = 7'h62;
    expect_stable = 0;

    @(negedge clk);
    expect_stable = 1;

    @(negedge clk);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
