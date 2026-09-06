// DESCRIPTION: Verilator: Four-state sensitivity and edge semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic state;
  logic [1:0] func_source;
  logic [3:0] value;

  int changed_count = 0;
  int posedge_count = 0;
  int negedge_count = 0;
  int edge_count = 0;
  int function_count = 0;
  int onehot_count = 0;
  int onehot0_count = 0;
  int countones_count = 0;
  int countbits_count = 0;
  int procedural_changed_count = 0;
  int procedural_posedge_count = 0;
  int procedural_negedge_count = 0;
  int index_calls = 0;
  int bit_calls = 0;

  function automatic logic [2:0] pure_value(input logic [1:0] source);
    return {source[0], 1'bz, source[1]};
  endfunction

  function automatic int impure_index();
    index_calls++;
    return 0;
  endfunction

  function automatic bit impure_bit();
    bit_calls++;
    return 1'b1;
  endfunction

  always @(state) changed_count++;
  always @(posedge state) posedge_count++;
  always @(negedge state) negedge_count++;
  always @(edge state) edge_count++;
  always @(pure_value(func_source)) function_count++;
  always @($onehot(value[impure_index() +: 3])) onehot_count++;
  always @($onehot0(value[impure_index() +: 3])) onehot0_count++;
  always @($countones(value[impure_index() +: 3])) countones_count++;
  always @($countbits({impure_bit(), value[2:0]}, '1)) countbits_count++;

  initial forever begin
    @(state);
    procedural_changed_count++;
  end
  initial forever begin
    @(posedge state);
    procedural_posedge_count++;
  end
  initial forever begin
    @(negedge state);
    procedural_negedge_count++;
  end

  initial begin
    int base_changed;
    int base_posedge;
    int base_negedge;
    int base_edge;
    int base_function;
    int base_onehot;
    int base_onehot0;
    int base_countones;
    int base_countbits;
    int base_procedural_changed;
    int base_procedural_posedge;
    int base_procedural_negedge;

    // Let the scheduler establish its initial sensitivity snapshots, then measure only the
    // driven transitions below.
    #1;
    base_changed = changed_count;
    base_posedge = posedge_count;
    base_negedge = negedge_count;
    base_edge = edge_count;
    base_function = function_count;
    base_onehot = onehot_count;
    base_onehot0 = onehot0_count;
    base_countones = countones_count;
    base_countbits = countbits_count;
    base_procedural_changed = procedural_changed_count;
    base_procedural_posedge = procedural_posedge_count;
    base_procedural_negedge = procedural_negedge_count;

    // IEEE edge table: X->0, 0->X, X->Z, Z->1, 1->Z, Z->0.
    state = 1'b0;
    #1 state = 1'bx;
    #1 state = 1'bz;
    #1 state = 1'b1;
    #1 state = 1'bz;
    #1 state = 1'b0;

    // A pure function returning a four-state packed value remains one sensitivity expression.
    // The last three transitions distinguish Z from X even when the ordinary payload is equal.
    #1 func_source = 2'b00;
    #1 func_source = 2'b01;
    #1 func_source = 2'bz1;
    #1 func_source = 2'bx1;
    #1 func_source = 2'b11;

    // Each system function contains a side-effecting subexpression.  Value and X/Z-mask
    // evaluation must share that subexpression rather than calling it once per representation.
    #1 value = 4'b0000;
    #1 value = 4'b0001;
    #1 value = 4'b0011;
    #1 value = 4'b0111;
    #1;

    `checkd(changed_count - base_changed, 6);
    `checkd(posedge_count - base_posedge, 2);
    `checkd(negedge_count - base_negedge, 3);
    `checkd(edge_count - base_edge, 5);
    `checkd(function_count - base_function, 5);
    `checkd(onehot_count - base_onehot, 2);
    `checkd(onehot0_count - base_onehot0, 1);
    `checkd(countones_count - base_countones, 3);
    `checkd(countbits_count - base_countbits, 3);
    `checkd(procedural_changed_count - base_procedural_changed, 6);
    `checkd(procedural_posedge_count - base_procedural_posedge, 2);
    `checkd(procedural_negedge_count - base_procedural_negedge, 3);
    // There are three sensitivity expressions using impure_index and one using impure_bit.
    // Every scheduler evaluation must therefore preserve this exact 3:1 ratio rather than
    // re-executing either call while separately deriving its value, X mask, and Z mask.
    if (bit_calls == 0 || index_calls != 3 * bit_calls) `stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
