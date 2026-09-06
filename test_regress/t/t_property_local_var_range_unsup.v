// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  int cyc;
  logic valid;

  // Keep the now-supported ranged-delay shape next to the remaining composite
  // boundaries so this negative test also protects against losing that support.
  property p_range;
    int prev;
    @(posedge clk) (valid,
    prev = cyc
    ) |-> ##[1:3] (cyc > prev);
  endproperty
  assert property (p_range);

  // A fixed-linear sequence `and` with read-only payload is supported; branch
  // match-item writes and the nested ranged compositions below remain separate
  // dynamic-payload boundaries.
  property p_composite;
    int snap;
    @(posedge clk) (valid,
    snap = cyc
    ) |-> (cyc == snap) and ##1 (cyc == snap + 1);
  endproperty
  assert property (p_composite);

  // Nested range delay inside the consequent's preExprp -- the outer
  // SExpr's recursion into preExprp errors, then the outer caller's
  // `if (errorEmitted) return -1;` after preLen recursion is exercised.
  property p_nested_in_pre;
    int snap;
    @(posedge clk) (valid,
    snap = cyc
    ) |-> (1'b1 ##[1:3] (cyc > snap)) ##2 (cyc > snap);
  endproperty
  assert property (p_nested_in_pre);

  // Nested range delay inside the consequent's exprp -- the outer
  // SExpr's recursion into exprp errors, then the outer caller's
  // `if (errorEmitted) return -1;` after bodyLen recursion is exercised.
  property p_nested_in_body;
    int snap;
    @(posedge clk) (valid,
    snap = cyc
    ) |-> ##2 (1'b1 ##[1:3] (cyc > snap));
  endproperty
  assert property (p_nested_in_body);

  // As an implication antecedent, every unbounded repetition endpoint must start a distinct
  // consequent. This all-endpoints consumer still needs the general runtime endpoint producer.
  property p_unbounded_repeated_nested_match_item;
    int snap;
    int endpoint;
    @(posedge clk) ((valid, snap = cyc) ##0
        (((1'b1 ##[1:3] (cyc > snap, endpoint = cyc)) ##1
            (cyc > endpoint))[*2:$])) |-> 1'b1;
  endproperty
  assert property (p_unbounded_repeated_nested_match_item);

  // This direct match item cannot use the static $past substitution when the consequent is an
  // unbounded composite sequence.  Keep the remaining NFA diagnostic reachable until that
  // endpoint graph moves to the dynamic attempt backend.
  int direct_snap;
  assert property (@(posedge clk) (valid, direct_snap = cyc) |->
      ((cyc > direct_snap) within (1'b1 ##[1:$] valid)));

  always @(posedge clk) begin
    cyc <= cyc + 1;
    valid <= (cyc == 2);
  end

endmodule
