// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// Each property exercises one unsupported-diagnostic path of the NFA lowering

module t (
    input clk
);

  bit a = 0, b = 0, c = 0, d = 0, e = 0;
  bit nfa_saved = 0;
  sequence s_nested; a ##1 b; endsequence

  // A disabled nested property cannot be expression-inlined into the
  // surrounding multi-cycle property.
  property p_disabled_nested;
    disable iff (a) b ##1 c;
  endproperty

  function automatic bit fbool();
    return a;
  endfunction

  // A named sequence instance is inlined, not rejected
  assert property (@(posedge clk) s_nested or e);

  // A function call is not a property instance
  assert property (@(posedge clk) fbool() ##1 b);

  // A user-written 'and' of implications is not a property if/case
  assert property (@(posedge clk) (a |-> 1'b1 ##1 b) and(c |-> 1'b1 ##2 d));

  // Property if/else without an action is lowered, not rejected
  assert property (@(posedge clk) if (a) 1'b1 ##1 b else 1'b1 ##2 c);

  // A multi-cycle property with no clocking event is left to later passes
  assert property (a [* 2]);

  assert property (@(posedge clk) a |-> p_disabled_nested) $display("pass");

  // A disabled property below a property-outcome composition needs cancellation to propagate
  // through that outcome tree.  Keep this boundary explicit until nested property-or owns it.
  assert property (@(posedge clk) (a |-> p_disabled_nested) or d);

  // A nexttime operand nested below property 'or' needs the general property-outcome attempt
  // plan before an antecedent match-item capture can flow through it.
  assert property (@(posedge clk) (a, nfa_saved = b) |->
                   (s_nexttime [2] nfa_saved) or c);

  // The static NFA cannot merge an unbounded branching followed-by antecedent without losing
  // endpoint identity and multiplicity.
  assert property (@(posedge clk) (((a ##[1:$] b) or c) #-# d));

  // A nested conjunction bypasses the process backend's top-level finite-and
  // specialization and must fail cleanly when one operand has range endpoints.
  assert property (@(posedge clk) (((1'b1 ##[1:2] b) and c) or e));

  // Process-backed property OR must not silently fall back to the set-valued NFA when endpoint
  // expansion exceeds the configured safety limit. There are 1025 endpoints here, so this also
  // locks the inclusive-range off-by-one boundary for the default limit of 1024.
  assert property (@(posedge clk) (a ##[1:1025] b) or c);

  // A range nested inside a fixed suffix uses the same limit but needs its own diagnostic path;
  // it must not degrade into the generic assertion-local-variable unsupported message.
  property p_nested_range_limit;
    bit saved;
    @(posedge clk) (a, saved = 1) |-> (1'b1 ##[1:1025] b) ##1 (saved && c);
  endproperty
  assert property (p_nested_range_limit);

  // Each delay is representable, but the combined process-schedule offset is not.  Reject it
  // before signed offset arithmetic can wrap and corrupt the generated schedule.
  property p_cumulative_delay_limit;
    int saved;
    @(posedge clk) (a, saved = 1) |->
        ##1073741824 b ##1073741824 (c && saved == 1);
  endproperty
  assert property (p_cumulative_delay_limit);

  // A ranged named sequence under an independently disabled nested property still needs a
  // multi-endpoint child-outcome policy. Reject it cleanly without leaving the sequence marked
  // as referenced after the enclosing property expression is removed.
  sequence s_disabled_range;
    b ##[1:2] c;
  endsequence
  property p_disabled_range;
    disable iff (a) s_disabled_range;
  endproperty
  assert property (@(posedge clk) d |-> p_disabled_range);

  // A ranged antecedent can start multiple child consequences. The nested disabled-property
  // path intentionally accepts only one fixed antecedent endpoint until it owns that
  // multiplicity explicitly.
  property p_disabled_ranged_implication;
    disable iff (a) (b ##[1:2] c) |-> d;
  endproperty
  assert property (@(posedge clk) e |-> p_disabled_ranged_implication);

endmodule
