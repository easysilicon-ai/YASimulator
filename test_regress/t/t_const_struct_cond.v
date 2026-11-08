// DESCRIPTION: Verilator: Repeated reduction of conditional struct field selections
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

`timescale 1ns/1ps
module t;
  typedef struct {
    bit [7:0] data;
    bit dv;
    bit er;
  } record_t;
  record_t records[10];
  int index_value;
  bit active;
  bit expected_value;

  // Bounds lowering produces conditional struct values. Folding these one-bit
  // fields reduces the new conditional again while its outer iterator is live.
  always_comb active = !(records[index_value].dv == 0 && records[index_value].er == 0);

  initial begin
    foreach (records[i]) records[i] = '{8'(i), 1'(i & 1), 1'(i % 3 == 0)};
    for (int value = -2; value < 13; value++) begin
      index_value = value;
      #1;
      expected_value = (value >= 0 && value < 10) && (value[0] || value % 3 == 0);
      `checkh(active, expected_value);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
