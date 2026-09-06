// DESCRIPTION: Verilator: Property-local payload through nested finite ranged paths
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int cyc = 0;
  int nested_pre_pass = 0;
  int nested_pre_fail = 0;
  int nested_body_pass = 0;
  int nested_body_fail = 0;
  int nested_item_pass = 0;
  int nested_item_fail = 0;
  int branch_item_pass = 0;
  int branch_item_fail = 0;
  int branch_item_cyc_sum = 0;
  int repeated_item_pass = 0;
  int repeated_item_fail = 0;
  int repeated_item_cyc_sum = 0;
  int external_fixed_snap = -1;
  int external_range_snap = -1;
  int external_item_updates = 0;
  int external_fixed_pass = 0;
  int external_fixed_fail = 0;
  int external_range_pass = 0;
  int external_range_fail = 0;

  // A sequence match item may update enclosing storage as well as assertion-local storage.
  // Its write target is live, while the assignment RHS remains sampled at the assertion clock.
  property external_fixed_match_item;
    @(posedge clk) ((cyc == 2), external_fixed_snap = cyc, external_item_updates += 1) |->
        ##1 (external_fixed_snap == 2);
  endproperty

  a_external_fixed: assert property (external_fixed_match_item) external_fixed_pass++;
  else external_fixed_fail++;

  // The same live match-item writes must survive the finite nested-range process path.  The
  // shorter candidate reaches its suffix too early; the later candidate completes at saved+3.
  property external_nested_range_match_item;
    @(posedge clk) ((cyc == 4), external_range_snap = cyc, external_item_updates += 10) |->
        (1'b1 ##[1:2] ((cyc == external_range_snap + 1)
                       || (cyc == external_range_snap + 2))) ##1
            (cyc == external_range_snap + 3);
  endproperty

  a_external_range: assert property (external_nested_range_match_item) external_range_pass++;
  else external_range_fail++;

  // The lower-bound range endpoint matches, but its ##1 suffix fails.  The upper-bound
  // endpoint must remain alive and complete the property; committing to the first range
  // endpoint would produce a false failure.
  property nested_range_in_prefix;
    int saved;
    @(posedge clk) ((cyc inside {[2:3]}), saved = cyc) |->
        (1'b1 ##[1:2] ((cyc == saved + 1) || (cyc == saved + 2))) ##1
            (cyc == saved + 3);
  endproperty

  a_nested_pre: assert property (nested_range_in_prefix) nested_pre_pass++;
  else nested_pre_fail++;

  // Exercise the symmetric AST shape: the nested finite range is in the endpoint of an outer
  // fixed concatenation.  Two adjacent starts retain separate saved values.
  property nested_range_in_endpoint;
    int saved;
    @(posedge clk) ((cyc inside {[2:3]}), saved = cyc) |->
        ##1 (1'b1 ##[1:2] (cyc == saved + 3));
  endproperty

  a_nested_body: assert property (nested_range_in_endpoint) nested_body_pass++;
  else nested_body_fail++;

  // Every expanded range endpoint owns its match-item result.  The lower candidate's suffix
  // fails, while the upper candidate retains its own endpoint value and succeeds.
  property nested_range_match_item;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc inside {[2:3]}), saved = cyc) |->
        (1'b1 ##[1:2] (((cyc == saved + 1) || (cyc == saved + 2)), endpoint = cyc)) ##1
            ((cyc == endpoint + 1) && (endpoint == saved + 2));
  endproperty

  a_nested_item: assert property (nested_range_match_item) nested_item_pass++;
  else nested_item_fail++;

  // At offset 2 the first OR branch writes its private endpoint before the second branch reads
  // its own value.  Shared property-local storage would overwrite the reader and falsely reject
  // the only successful branch.
  property branch_local_match_item;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc inside {[2:3]}), saved = cyc) |->
        ((##2 (1'b1, endpoint = saved + 20) ##1 1'b0) or
         (##1 (1'b1, endpoint = saved + 10) ##1 (endpoint == saved + 10)));
  endproperty

  a_branch_item: assert property (branch_local_match_item) begin
    branch_item_pass++;
    branch_item_cyc_sum += $sampled(cyc);
  end else branch_item_fail++;

  // For an unbounded consecutive repetition used as an implication consequent, the first
  // legal minimum-count endpoint completes the property. Its finite endpoint paths retain
  // private match-item state; later repetition endpoints cannot change the completed outcome.
  property repeated_nested_match_item;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc inside {[2:3]}), saved = cyc) |->
        (((1'b1 ##[1:2] (cyc > saved, endpoint = cyc)) ##1
            (cyc == endpoint + 1))[*2:$]);
  endproperty

  a_repeated_item: assert property (repeated_nested_match_item) begin
    repeated_item_pass++;
    repeated_item_cyc_sum += $sampled(cyc);
  end
  else repeated_item_fail++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 12) begin
      if (nested_pre_pass != 2 || nested_pre_fail != 0 || nested_body_pass != 2
          || nested_body_fail != 0 || nested_item_pass != 2 || nested_item_fail != 0
          || branch_item_pass != 2 || branch_item_fail != 0 || branch_item_cyc_sum != 9
          || repeated_item_pass != 2 || repeated_item_fail != 0
          || repeated_item_cyc_sum != 15 || external_fixed_snap != 2
          || external_range_snap != 4 || external_item_updates != 11
          || external_fixed_pass != 1 || external_fixed_fail != 0
          || external_range_pass != 1 || external_range_fail != 0) begin
        $write("%%Error: pre=%0d/%0d body=%0d/%0d item=%0d/%0d branch=%0d/%0d sum=%0d rep=%0d/%0d/%0d ext=%0d/%0d/%0d/%0d/%0d/%0d/%0d\n",
               nested_pre_pass, nested_pre_fail, nested_body_pass, nested_body_fail,
               nested_item_pass, nested_item_fail, branch_item_pass, branch_item_fail,
               branch_item_cyc_sum, repeated_item_pass, repeated_item_fail,
               repeated_item_cyc_sum, external_fixed_snap, external_range_snap,
               external_item_updates, external_fixed_pass, external_fixed_fail,
               external_range_pass, external_range_fail);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
