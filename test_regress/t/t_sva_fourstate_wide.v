// DESCRIPTION: Verilator: Wide mixed-width four-state expressions in assertions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic clk = 0;
  logic [63:0] value64;
  logic [63:0] expected64;
  logic [64:0] value65;
  logic [64:0] expected65;
  logic [127:0] value128;
  logic [127:0] expected128;
  logic [128:0] value129;
  logic [128:0] expected129;
  logic signed [15:0] pow_base;
  logic signed [15:0] pow_exponent;
  logic signed [34:0] pow_result;
  int assertion_hits = 0;
  int cover_hits = 0;

  assign pow_result = pow_base ** pow_exponent;

  wide_case_eq: assert property (@(posedge clk) value129 === expected129)
    assertion_hits++;
  else $error("wide sampled case equality failed");

  wide_mixed_neq: cover property (@(posedge clk) value129 !== value64) cover_hits++;

  task automatic check_task(input logic [128:0] value);
    assert ($isunknown(value));
    assert ($countones(value) == 1);
    assert ($countbits(value, 'x) == 1);
    assert ($countbits(value, 'z) == 1);
  endtask

  initial begin
    value64 = '0;
    value64[0] = 1'b1;
    value64[62] = 1'bz;
    value64[63] = 1'bx;
    expected64 = value64;

    value65 = '0;
    value65[0] = 1'b1;
    value65[63] = 1'bz;
    value65[64] = 1'bx;
    expected65 = value65;

    value128 = '0;
    value128[0] = 1'b1;
    value128[126] = 1'bz;
    value128[127] = 1'bx;
    expected128 = value128;

    value129 = '0;
    value129[0] = 1'b1;
    value129[127] = 1'bz;
    value129[128] = 1'bx;
    expected129 = value129;
    pow_base = 2;
    pow_exponent = 3;

    #1;
    assert (value64 === expected64);
    assert (value65 === expected65);
    assert (value128 === expected128);
    assert (value129 === expected129);
    assert (value64 !== '0);
    assert (value65 !== value64);
    assert (value128 !== value65);
    assert (value129 !== value128);
    assert ((value65 == value64) === 1'bx);
    assert ((value65 != value64) === 1'bx);
    assert ((value129 == value64) === 1'bx);
    assert ((value129 != value64) === 1'bx);
    expected65[1] = 1'b1;
    assert ((value65 == expected65) === 1'b0);
    assert ((value65 != expected65) === 1'b1);
    expected65[1] = 1'b0;
    assert ($isunknown(value64));
    assert ($isunknown(value65));
    assert ($isunknown(value128));
    assert ($isunknown(value129));
    assert ($countones(value129) == 1);
    assert ($countbits(value129, '0) == 126);
    assert ($countbits(value129, '1) == 1);
    assert ($countbits(value129, 'x, 'z) == 2);
    assert (pow_result === 35'sd8);
    check_task(value129);

    clk = 1;
    #1;
    assert (assertion_hits == 1);
    assert (cover_hits == 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
