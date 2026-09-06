// DESCRIPTION: Verilator: IEEE 1800 SVA local-variable matrix B tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t (
    input clk
);
  int cyc = 0;
  int pass91 = 0;
  int pass92 = 0;
  int calls97 = 0;
  int calls99 = 0;
  int value99 = -1;
  int named_local_hits = 0;
  int named_local_hits2 = 0;
  int named_nested_hits = 0;
  int named_property_hits = 0;
  int named_property_local_hits = 0;
  int outer_property_hits = 0;
  int outer_property_hits2 = 0;
  int named_goto_hits = 0;
  int named_init_hits = 0;
  int named_init_imp_hits = 0;
  int named_init_prop_hits = 0;
  int named_init_calls = 0;
  int embedded_first_hits = 0;
  int embedded_first_value = -1;
  int embedded_first_nonoverlap_hits = 0;
  int embedded_first_nonoverlap_value = -1;
  int branch_local_hits = 0;
  int branch_local_calls = 0;
  int branch_local_sum = 0;
  int branch_nonoverlap_hits = 0;
  int branch_nonoverlap_calls = 0;
  int branch_nonoverlap_sum = 0;
  int branch_init_hits = 0;
  int branch_init_calls = 0;

  function void bump97();
    calls97++;
  endfunction

  function void record99(input int value);
    calls99++;
    value99 = value;
  endfunction

  function int init_named_local();
    named_init_calls++;
    return 7;
  endfunction

  function void record_embedded_first(input int value);
    embedded_first_value = value;
  endfunction

  function void record_embedded_first_nonoverlap(input int value);
    embedded_first_nonoverlap_value = value;
  endfunction

  function void record_branch_local(input int value);
    branch_local_calls++;
    branch_local_sum += value;
  endfunction

  function void record_branch_nonoverlap(input int value);
    branch_nonoverlap_calls++;
    branch_nonoverlap_sum += value;
  endfunction

  function int init_branch_property();
    branch_init_calls++;
    return 0;
  endfunction

  // SVA-091: Adjacent attempts retain their own fixed-delay captured values.
  property prop_sva091;
    logic [6:0] saved;
    @(posedge clk) ((cyc inside {[1:3]}), saved = cyc[6:0]) |->
                   ##2 (saved == 7'(cyc - 2));
  endproperty
  a_sva091: assert property (prop_sva091);
  else $error("SVA-091 per-attempt capture failed");

  // SVA-092: A match-item assignment is visible at a later endpoint.
  property prop_sva092;
    int saved;
    @(posedge clk) ((cyc == 2), saved = cyc + 11) |=>
                   ##1 (saved == cyc + 9);
  endproperty
  a_sva092: assert property (prop_sva092);
  else $error("SVA-092 local assignment failed");

  // SVA-097: A void function runs only when its sequence element matches.
  a_sva097: assert property (@(posedge clk)
                            ((cyc == 4), bump97()) |-> 1'b1)
  else $error("SVA-097 function match item failed");

  // SVA-099: Match items execute left-to-right; the call sees the assignment.
  property prop_sva099;
    int saved;
    @(posedge clk) ((cyc == 5), saved = cyc + 20, record99(saved)) |->
                   (saved == 25);
  endproperty
  a_sva099: assert property (prop_sva099)
  else $error("SVA-099 match-item order failed");

  // A named sequence declaration owns a fresh local for every overlapping attempt. At cycle 2
  // the old attempt must still hold 1 while the new attempt captures 2; a shared temp would
  // spuriously match both attempts instead of only the second one at cycle 3.
  sequence seq_named_local;
    int saved;
    ((cyc inside {[1 : 2]}), saved = cyc) ##1
        (saved == ((cyc == 3) ? 2 : cyc));
  endsequence
  c_named_local: cover property (@(posedge clk) seq_named_local) named_local_hits++;
  c_named_local_again: cover property (@(posedge clk) seq_named_local) named_local_hits2++;

  sequence seq_named_outer;
    seq_named_local;
  endsequence
  c_named_nested: cover property (@(posedge clk) seq_named_outer) named_nested_hits++;

  property prop_named_sequence;
    @(posedge clk) seq_named_outer;
  endproperty
  c_named_property: cover property (prop_named_sequence) named_property_hits++;

  sequence seq_named_arg(int outer_saved);
    int saved;
    ((cyc inside {[1 : 2]}), saved = cyc) ##1
        ((saved == ((cyc == 3) ? 2 : cyc)) && (outer_saved == saved));
  endsequence

  property prop_named_property_local;
    int outer_saved;
    @(posedge clk) ((cyc inside {[1 : 2]}), outer_saved = cyc) |->
        seq_named_arg(outer_saved);
  endproperty
  c_named_property_local: cover property (prop_named_property_local)
      named_property_local_hits++;

  property prop_outer_property_chain;
    prop_named_property_local;
  endproperty
  c_outer_property_chain: cover property (prop_outer_property_chain) outer_property_hits++;
  c_outer_property_chain_again: cover property (prop_outer_property_chain)
      outer_property_hits2++;

  // OpenTitan-style payload flow: capture, skip an arbitrary gap until the first goto match,
  // then compare the saved value at the same endpoint through ##0.
  sequence seq_named_goto;
    int saved;
    ((cyc == 1), saved = 10) ##1 (cyc == 3)[->1] ##0 (saved == 10);
  endsequence
  c_named_goto: cover property (@(posedge clk) seq_named_goto) named_goto_hits++;

  // An explicit sequence-local initializer is a call-site prologue. The bare and property-call
  // forms prove it runs before the first sequence element; the implication form proves it does
  // not run for vacuous antecedent attempts.
  /* verilator lint_off IMPLICITSTATIC */
  sequence seq_named_init;
    int saved = 7;
    ((cyc == 2) && (saved == 7), saved = cyc) ##1 (saved == 2);
  endsequence

  sequence seq_named_init_imp;
    int saved = init_named_local();
    (saved == 7) ##1 (saved == 7);
  endsequence
  /* verilator lint_on IMPLICITSTATIC */

  c_named_init: cover property (@(posedge clk) seq_named_init) named_init_hits++;
  c_named_init_imp: cover property (@(posedge clk) (cyc == 4) |-> seq_named_init_imp)
      named_init_imp_hits++;

  property prop_named_init;
    @(posedge clk) seq_named_init;
  endproperty
  c_named_init_prop: cover property (prop_named_init) named_init_prop_hits++;

  // A first_match payload used as an implication consequent executes its match item at the
  // selected earliest endpoint. The non-overlapped form starts the consequent one tick later.
  c_embedded_first: cover property (
      @(posedge clk) (cyc == 2) |->
          first_match((1'b1 ##[1:2] (cyc >= 3)), record_embedded_first(cyc)))
      embedded_first_hits++;
  c_embedded_first_nonoverlap: cover property (
      @(posedge clk) (cyc == 2) |=>
          first_match((1'b1 ##[1:2] (cyc >= 4)),
                      record_embedded_first_nonoverlap(cyc)))
      embedded_first_nonoverlap_hits++;

  // SVA-094: Each matching sequence-or branch owns a copy of the property local. Two branches
  // match at cycle 2 and the right branch also matches at cycle 3, producing three independent
  // continuations with payload values 1, 2, and 2.
  property prop_sva094;
    int selected;
    @(posedge clk)
      (((cyc == 2), selected = 1) or
       ((cyc inside {2, 3}), selected = 2)) |->
          ##1 ((selected inside {1, 2}), record_branch_local(selected));
  endproperty
  c_sva094: cover property (prop_sva094) branch_local_hits++;

  property prop_branch_nonoverlap;
    int selected;
    @(posedge clk)
      (((cyc == 5), selected = 3) or ((cyc == 5), selected = 4)) |=>
          ##1 ((cyc == 7), record_branch_nonoverlap(selected));
  endproperty
  c_branch_nonoverlap: cover property (prop_branch_nonoverlap)
      branch_nonoverlap_hits++;

  // A property-local initializer runs once for each property attempt, before sequence-or creates
  // branch-local copies. At cycle 8 both branches match, but the initializer must not run twice.
  property prop_branch_init;
    int selected = init_branch_property();
    @(posedge clk)
      (((cyc == 8), selected = 5) or ((cyc == 8), selected = 6)) |->
          ##1 (selected inside {5, 6});
  endproperty
  c_branch_init: cover property (prop_branch_init) branch_init_hits++;

  c_sva091: cover property (@(posedge clk) cyc == 3);
  c_sva092: cover property (@(posedge clk) cyc == 2);
  c_sva097: cover property (@(posedge clk) cyc == 4);
  c_sva099: cover property (@(posedge clk) cyc == 5);

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc inside {[1:3]}) pass91++;
    if (cyc == 2) pass92++;
  end

  always @(negedge clk) begin
    if (cyc == 10) begin
      `checkd(pass91, 3);
      `checkd(pass92, 1);
      `checkd(calls97, 1);
      `checkd(calls99, 1);
      `checkd(value99, 25);
      `checkd(named_local_hits, 1);
      `checkd(named_local_hits2, 1);
      `checkd(named_nested_hits, 1);
      `checkd(named_property_hits, 1);
      `checkd(named_property_local_hits, 1);
      `checkd(outer_property_hits, 1);
      `checkd(outer_property_hits2, 1);
      `checkd(named_goto_hits, 1);
      `checkd(named_init_hits, 1);
      `checkd(named_init_imp_hits, 1);
      `checkd(named_init_prop_hits, 1);
      `checkd(named_init_calls, 1);
      `checkd(embedded_first_hits, 1);
      `checkd(embedded_first_value, 3);
      `checkd(embedded_first_nonoverlap_hits, 1);
      `checkd(embedded_first_nonoverlap_value, 4);
      `checkd(branch_local_hits, 3);
      `checkd(branch_local_calls, 3);
      `checkd(branch_local_sum, 5);
      `checkd(branch_nonoverlap_hits, 2);
      `checkd(branch_nonoverlap_calls, 2);
      `checkd(branch_nonoverlap_sum, 7);
      `checkd(branch_init_hits, 2);
      `checkd(branch_init_calls, 10);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
