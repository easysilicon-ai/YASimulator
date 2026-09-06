// DESCRIPTION: Verilator: V3AssertPre unsupported SVA diagnostics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit clk2,
    input bit a,
    input bit b,
    input bit c,
    input bit d
);
  function void note_match();
  endfunction

  sequence clocked_s;
    @(posedge clk2) b;
  endsequence

  sequence first_with_item_s;
    (first_match(a ##[1:2] b), note_match());
  endsequence

  sequence branching_first_with_item_s;
    (first_match((a ##1 b) or (c ##2 d)), note_match());
  endsequence

  // A destination clock embedded without the clock-flow operators supported by the process
  // lowerer must be rejected instead of silently sampled on clk.
  c_clock_handoff: cover property (@(posedge clk)
      if (a) clocked_s else b);

  // first_match match items need an attempt-owned endpoint.  The following three legal forms
  // exercise respectively an embedded first_match, a branching search, and a nested match item.
  a_first_embedded: assert property (@(posedge clk)
      first_with_item_s or c);

  // An unbounded branch has no finite earliest-endpoint plan.
  a_first_nonlinear: assert property (@(posedge clk)
      first_match((a ##[1:$] b) or (c ##2 d), note_match()));

  // The inner item belongs to a nonlinear throughout operand.  It must not execute before the
  // outer first_match has selected an endpoint.
  a_first_nested_throughout: assert property (@(posedge clk)
      first_match((a, note_match()) throughout (b ##1 c), note_match()));

  // An open range whose suffix itself branches needs a general unbounded endpoint graph. The
  // fixed-linear multi-cycle suffix is covered by t_first_match_unbounded_suffix.
  a_first_unbounded_branching_suffix: assert property (@(posedge clk)
      first_match(a ##[1:$] ((b ##1 c) or (c ##2 d)), note_match()));

  // An occurrence repetition has a variable completion endpoint and cannot use the fixed-state
  // suffix queue even when its repetition count is exact.
  a_first_unbounded_goto_suffix: assert property (@(posedge clk)
      first_match(a ##[1:$] b[->2], note_match()));

  property first_branch_local_p;
    int payload;
    first_match(((a, payload = 1) ##[1:$] b) or ((c, payload = 2) ##2 d), note_match());
  endproperty

  // An unbounded branch-local payload needs a runtime endpoint producer and merge.
  a_first_nested_item: assert property (@(posedge clk) first_branch_local_p);

  // A match-item first_match embedded under property iff has no single endpoint-selection
  // owner yet.  Reject it instead of treating the match item as a Boolean expression.
  a_first_property_iff: assert property (@(posedge clk)
      (first_with_item_s iff c));

  // A branch-producing first_match still needs the general nested property-outcome producer.
  a_branching_first_property_iff: assert property (@(posedge clk)
      (branching_first_with_item_s iff c));

  // An unbounded intersect carrying match-item side effects cannot use the finite endpoint
  // composition backend.
  a_intersect_item: assert property (@(posedge clk)
      ((a, note_match()) ##[1:$] b) intersect (c ##1 d));

  initial begin
    // expect is blocking; this non-linear unbounded body has no finite earliest-endpoint plan.
    expect (@(posedge clk) (a ##[1:$] b) or (c ##1 d));
  end

  // This composition combines an unbounded sequence with a destination-clock handoff.
  a_multiclock_nonlinear: assert property (@(posedge clk)
      ((a ##[1:$] b) and clocked_s));

endmodule
