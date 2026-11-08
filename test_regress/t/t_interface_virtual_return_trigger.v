// DESCRIPTION: Verilator: Nested interface method writes trigger observers
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface leaf_if;
  bit value;
endinterface

interface child_if;
  leaf_if leaf();
endinterface

interface parent_if;
  child_if child();
  task set_value(bit value);
    parent_if.child.leaf.value = value;
  endtask
endinterface

module t;
  timeunit 1ns;
  timeprecision 1ps;
  parent_if first();
  parent_if second();
  virtual parent_if vif;
  int first_edges;
  int second_edges;
  bit first_seen;
  bit second_seen;

  always @(posedge first.child.leaf.value) ++first_edges;
  always @(posedge second.child.leaf.value) ++second_edges;
  always_comb first_seen = first.child.leaf.value;
  always_comb second_seen = second.child.leaf.value;

  initial begin
    #1;
    vif = first;
    vif.set_value(1);
    #1;
    if (first_edges != 1 || second_edges != 0 || !first_seen || second_seen) $stop;
    vif = second;
    vif.set_value(1);
    #1;
    if (first_edges != 1 || second_edges != 1 || !first_seen || !second_seen) $stop;
    vif.set_value(0);
    #1;
    if (first_edges != 1 || second_edges != 1 || !first_seen || second_seen) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
