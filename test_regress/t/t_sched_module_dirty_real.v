// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;
  real value0;
  real value1;
  real value2;
  real value3;
  real value4;
  real value5;
  real value6;
  real value7;
  logic [63:0] total;
  logic [63:0] expected;
  int stimulus;
  int changes = 0;

  always_comb total = $realtobits(value0) ^ $realtobits(value1) ^ $realtobits(value2) ^ $realtobits(value3) ^ $realtobits(value4) ^ $realtobits(value5) ^ $realtobits(value6) ^ $realtobits(value7);
  always @(total) ++changes;

  initial begin
    stimulus = int'($urandom_range(1, 1000));
    value0 = $itor(stimulus + 0);
    value1 = $itor(stimulus + 1);
    value2 = $itor(stimulus + 2);
    value3 = $itor(stimulus + 3);
    value4 = $itor(stimulus + 4);
    value5 = $itor(stimulus + 5);
    value6 = $itor(stimulus + 6);
    value7 = $itor(stimulus + 7);
    #1;
    expected = total ^ $realtobits(value0);
    value0 = 0.0;
    #1;
    if (total !== expected) $stop;
    value0 = -0.0;
    expected ^= 64'h8000000000000000;
    #1;
    if (total !== expected) $stop;
    value0 = $bitstoreal(64'h7ff8000000000042);
    expected ^= 64'hfff8000000000042;
    #1;
    if (total !== expected) $stop;
    value0 = $bitstoreal(64'h7ff8000000000099);
    expected ^= 64'hdb;
    #1;
    if (total !== expected) $stop;
    #3;
    if (total !== expected || changes < 5) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
