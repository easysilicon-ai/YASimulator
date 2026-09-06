// DESCRIPTION: Verilator: Nonlinear finite sequences in property if/case branches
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
  int if_passes = 0;
  int if_failures = 0;
  int if_covers = 0;
  int expected_failures = 0;
  int and_passes = 0;
  int case_passes = 0;
  int case_failures = 0;
  int case_covers = 0;
  int nested_passes = 0;
  int continuation_passes = 0;
  int continuation_failures = 0;
  int continuation_covers = 0;
  int suffix_passes = 0;
  int suffix_failures = 0;
  int suffix_covers = 0;

  initial $assertvacuousoff;

  property p_if_or;
    int saved;
    if (cyc == 1)
      (((1'b1, saved = cyc) ##1 1'b0)
       or ((1'b1, saved = cyc) ##2 (saved == 1 && cyc == 3)))
    else
      ((cyc == 5) |-> ((1'b1, saved = cyc) ##1 (saved == 5 && cyc == 6)));
  endproperty

  // Each enabled start selects one branch.  The true branch retains both OR paths and its
  // private property local until the later endpoint; the false branch must not start them.
  assert property (@(posedge clk) p_if_or)
    if_passes++;
  else
    if_failures++;
  cover property (@(posedge clk) p_if_or)
    if_covers++;

  // Failure is delayed until both alternatives of the selected branch have exhausted.
  assert property (@(posedge clk)
                   if (cyc == 8) ((1'b1 ##1 1'b0) or (1'b1 ##2 1'b0))
                   else (1'b0 |-> 1'b0))
  else expected_failures++;

  // A selected sequence-and consumes the explicit endpoint-token coordinator and resolves once
  // at the later participant endpoint.
  assert property (@(posedge clk)
                   if (cyc == 11) ((1'b1 ##1 (cyc == 12)) and
                                   (1'b1 ##2 (cyc == 13)))
                   else (1'b0 |-> 1'b0))
    and_passes++;
  else `stop;

  property p_case_composite;
    case (cyc)
      17: (1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 19));
      20: (1'b1 ##1 (cyc == 21)) and (1'b1 ##2 (cyc == 22));
      default: 1'b0 |-> 1'b0;
    endcase
  endproperty

  assert property (@(posedge clk) p_case_composite)
    case_passes++;
  else
    case_failures++;
  cover property (@(posedge clk) p_case_composite)
    case_covers++;

  // Recursive property-control dispatch: an inner if owns a nonlinear OR branch.
  assert property (@(posedge clk)
                   if (cyc == 24)
                     if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 26)))
                     else 1'b0
                   else (1'b0 |-> 1'b0))
    nested_passes++;
  else `stop;

  // A finite nonlinear property-control tree can be the consequent continuation of an outer
  // implication.  The outer antecedent remains vacuous on every other start.
  assert property (@(posedge clk)
                   (cyc == 28) |->
                     if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 30)))
                     else 1'b0)
    continuation_passes++;
  else continuation_failures++;
  cover property (@(posedge clk)
                  (cyc == 28) |->
                    if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 30)))
                    else 1'b0)
    continuation_covers++;

  // Exhaustion is propagated through the outer implication exactly once.
  assert property (@(posedge clk)
                   (cyc == 31) |->
                     if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 1'b0))
                     else 1'b1)
    continuation_passes++;
  else continuation_failures++;

  // The property-control consumer can itself follow a delayed implication endpoint.
  assert property (@(posedge clk)
                   (cyc == 34) |->
                     ((1'b1 ##1 (cyc == 35)) |->
                        if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 37)))
                        else 1'b0))
    continuation_passes++;
  else continuation_failures++;

  // Case selection uses the same explicit success continuation.
  assert property (@(posedge clk)
                   (cyc == 38) |->
                     case (1'b1)
                       1'b1: (1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 40));
                       default: 1'b0;
                     endcase)
    continuation_passes++;
  else continuation_failures++;
  cover property (@(posedge clk)
                  (cyc == 38) |->
                    case (1'b1)
                      1'b1: (1'b1 ##1 1'b0) or (1'b1 ##2 (cyc == 40));
                      default: 1'b0;
                    endcase)
    continuation_covers++;

  // The property-control result can be the prefix of a longer sequence.  In this grammar shape
  // the final ##2 belongs to the enclosing sequence, so it must start only after the selected
  // branch has completed.  The true branch completes at cycle 45 and the suffix at cycle 47.
  assert property (@(posedge clk)
                   (cyc == 44) |->
                     if (1'b1) 1'b1 ##1 (cyc == 45)
                     else 1'b0 ##2 (cyc == 47))
    suffix_passes++;
  else suffix_failures++;
  cover property (@(posedge clk)
                  (cyc == 44) |->
                    if (1'b1) 1'b1 ##1 (cyc == 45)
                    else 1'b0 ##2 (cyc == 47))
    suffix_covers++;

  // A false selector takes the zero-cycle else branch, then starts the outer suffix.  This also
  // proves that an unselected multi-cycle branch neither delays nor resolves the attempt.
  assert property (@(posedge clk)
                   (cyc == 48) |->
                     if (1'b0) 1'b0 ##1 1'b0
                     else 1'b1 ##2 (cyc == 50))
    suffix_passes++;
  else suffix_failures++;
  cover property (@(posedge clk)
                  (cyc == 48) |->
                    if (1'b0) 1'b0 ##1 1'b0
                    else 1'b1 ##2 (cyc == 50))
    suffix_covers++;

  // Case selection uses the same continuation, and a false suffix must reject exactly once.
  assert property (@(posedge clk)
                   (cyc == 52) |->
                     case (1'b1)
                       1'b1: 1'b1 ##1 (cyc == 53);
                       default: 1'b0;
                     endcase ##2 (cyc == 55))
    suffix_passes++;
  else suffix_failures++;
  assert property (@(posedge clk)
                   (cyc == 56) |->
                     if (1'b1) 1'b1 ##1 (cyc == 57)
                     else 1'b0 ##2 1'b0)
    suffix_passes++;
  else suffix_failures++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 61) begin
      `checkd(if_passes, 2);
      `checkd(if_failures, 0);
      `checkd(if_covers, 2);
      `checkd(expected_failures, 1);
      `checkd(and_passes, 1);
      `checkd(case_passes, 2);
      `checkd(case_failures, 0);
      `checkd(case_covers, 2);
      `checkd(nested_passes, 1);
      `checkd(continuation_passes, 3);
      `checkd(continuation_failures, 1);
      `checkd(continuation_covers, 2);
      `checkd(suffix_passes, 3);
      `checkd(suffix_failures, 1);
      `checkd(suffix_covers, 2);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
