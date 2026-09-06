// DESCRIPTION: Verilator: Temporal property implies and iff outcomes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  bit clk = 0;
  bit one = 1;
  bit zero = 0;

  int implies_left_fail_pass = 0;
  int implies_left_fail_fail = 0;
  int implies_right_pass_pass = 0;
  int implies_right_pass_fail = 0;
  int implies_final_pass = 0;
  int implies_final_fail = 0;
  int iff_both_pass_pass = 0;
  int iff_both_pass_fail = 0;
  int iff_both_fail_pass = 0;
  int iff_both_fail_fail = 0;
  int iff_unequal_lr_pass = 0;
  int iff_unequal_lr_fail = 0;
  int iff_unequal_rl_pass = 0;
  int iff_unequal_rl_fail = 0;
  int iff_same_tick_pass = 0;
  int iff_same_tick_fail = 0;
  int not_iff_pass = 0;
  int not_iff_fail = 0;
  int overlap_pass = 0;
  int overlap_fail = 0;
  int cover_hits = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int implication_operand_pass = 0;
  int implication_operand_fail = 0;
  int followed_operand_pass = 0;
  int followed_operand_fail = 0;
  int followed_or_pass = 0;
  int followed_or_fail = 0;
  int followed_and_pass = 0;
  int followed_and_fail = 0;
  int nested_binary_pass = 0;
  int nested_binary_fail = 0;
  int first_match_item_hits = 0;
  int first_match_iff_pass = 0;
  int first_match_iff_fail = 0;
  bit cancel = 0;

  always #5 clk = !clk;

  initial $assertvacuousoff;

  function void note_first_match();
    first_match_item_hits++;
  endfunction

  property first_match_iff_p(bit right_value, int capture_value);
    (first_match(one ##[1:2] (capture_value != 0)), note_first_match()) iff
        (one ##2 right_value);
  endproperty

  // A procedural concurrent assertion creates exactly one root attempt.  This avoids adding
  // an outer implication merely to gate the property connective under test.
  task automatic arm_implies_left_fail;
    assert property (@(posedge clk)
                     (one ##1 zero) implies (one ##2 one))
      implies_left_fail_pass++;
    else
      implies_left_fail_fail++;
  endtask

  task automatic arm_implies_right_pass;
    assert property (@(posedge clk)
                     (one ##2 one) implies (one ##1 one))
      implies_right_pass_pass++;
    else
      implies_right_pass_fail++;
  endtask

  task automatic arm_implies_final_fail;
    assert property (@(posedge clk)
                     (one ##1 one) implies (one ##2 zero))
      implies_final_pass++;
    else
      implies_final_fail++;
  endtask

  task automatic arm_iff_both_pass;
    assert property (@(posedge clk)
                     (one ##1 one) iff (one ##2 one))
      iff_both_pass_pass++;
    else
      iff_both_pass_fail++;
  endtask

  task automatic arm_iff_both_fail;
    assert property (@(posedge clk)
                     (one ##1 zero) iff (one ##2 zero))
      iff_both_fail_pass++;
    else
      iff_both_fail_fail++;
  endtask

  task automatic arm_iff_unequal_lr;
    assert property (@(posedge clk)
                     (one ##1 one) iff (one ##2 zero))
      iff_unequal_lr_pass++;
    else
      iff_unequal_lr_fail++;
  endtask

  task automatic arm_iff_unequal_rl;
    assert property (@(posedge clk)
                     (one ##2 zero) iff (one ##1 one))
      iff_unequal_rl_pass++;
    else
      iff_unequal_rl_fail++;
  endtask

  task automatic arm_iff_same_tick;
    assert property (@(posedge clk)
                     (one ##1 one) iff (one ##1 one))
      iff_same_tick_pass++;
    else
      iff_same_tick_fail++;
  endtask

  task automatic arm_not_iff;
    assert property (@(posedge clk)
                     not ((one ##1 one) iff (one ##2 zero)))
      not_iff_pass++;
    else
      not_iff_fail++;
  endtask

  // Two calls to this one source location overlap.  The automatic arguments therefore also
  // check that the two binary-outcome records belong to the activation, not to the statement.
  task automatic arm_overlap(input bit left_ok, input bit right_ok);
    assert property (@(posedge clk)
                     (one ##1 left_ok) iff (one ##2 right_ok))
      overlap_pass++;
    else
      overlap_fail++;
  endtask

  task automatic arm_cover(input bit left_ok, input bit right_ok);
    cover property (@(posedge clk)
                    (one ##1 left_ok) iff (one ##2 right_ok))
      cover_hits++;
  endtask

  task automatic arm_disabled;
    assert property (@(posedge clk) disable iff (cancel)
                     (one ##2 one) iff (one ##3 one))
      disabled_pass++;
    else
      disabled_fail++;
  endtask

  task automatic arm_implication_operands(input bit a, input bit b, input bit c,
                                           input bit d);
    assert property (@(posedge clk)
                     (((one ##1 a) |-> (one ##1 b)) iff
                      ((one ##1 c) |-> (one ##2 d))))
      implication_operand_pass++;
    else
      implication_operand_fail++;
  endtask

  task automatic arm_followed_operand(input bit a, input bit b);
    assert property (@(posedge clk)
                     (((one ##1 a) #-# (one ##1 b)) implies (one ##2 zero)))
      followed_operand_pass++;
    else
      followed_operand_fail++;
  endtask

  task automatic arm_followed_or(input bit ant, input bit cons, input bit right_value);
    assert property (@(posedge clk)
                     (((one ##1 ant) #-# (one ##1 cons)) or
                      (one ##2 right_value)))
      followed_or_pass++;
    else
      followed_or_fail++;
  endtask

  task automatic arm_followed_and(input bit ant, input bit cons, input bit right_value);
    assert property (@(posedge clk)
                     (((one ##1 ant) #=# cons) and
                      (one ##3 right_value)))
      followed_and_pass++;
    else
      followed_and_fail++;
  endtask

  task automatic arm_nested_binary(input bit right_value);
    assert property (@(posedge clk)
                     (((one ##1 one) iff (one ##2 one)) iff
                      ((one ##1 one) implies (one ##2 right_value))))
      nested_binary_pass++;
    else
      nested_binary_fail++;
  endtask

  task automatic arm_first_match_iff(input bit right_value, input int capture_value);
    assert property (@(posedge clk) first_match_iff_p(right_value, capture_value))
      first_match_iff_pass++;
    else
      first_match_iff_fail++;
  endtask

  initial begin
    #1;
    arm_implies_left_fail();
    arm_implies_right_pass();
    arm_implies_final_fail();
    arm_iff_both_pass();
    arm_iff_both_fail();
    arm_iff_unequal_lr();
    arm_iff_unequal_rl();
    arm_iff_same_tick();
    arm_not_iff();

    // First assertion clock starts every operand; the following clock is the +1 endpoint.
    @(posedge clk);
    @(posedge clk);
    #1;
    `checkd(implies_left_fail_pass, 1);
    `checkd(implies_left_fail_fail, 0);
    `checkd(implies_right_pass_pass, 1);
    `checkd(implies_right_pass_fail, 0);
    `checkd(implies_final_pass, 0);
    `checkd(implies_final_fail, 0);
    `checkd(iff_same_tick_pass, 1);
    `checkd(iff_same_tick_fail, 0);
    `checkd(iff_both_pass_pass, 0);
    `checkd(iff_both_fail_pass, 0);

    // Every unresolved comparison obtains its second operand outcome at the +2 endpoint.
    @(posedge clk);
    #1;
    `checkd(implies_final_pass, 0);
    `checkd(implies_final_fail, 1);
    `checkd(iff_both_pass_pass, 1);
    `checkd(iff_both_pass_fail, 0);
    `checkd(iff_both_fail_pass, 1);
    `checkd(iff_both_fail_fail, 0);
    `checkd(iff_unequal_lr_pass, 0);
    `checkd(iff_unequal_lr_fail, 1);
    `checkd(iff_unequal_rl_pass, 0);
    `checkd(iff_unequal_rl_fail, 1);
    `checkd(not_iff_pass, 1);
    `checkd(not_iff_fail, 0);

    // Re-enter one assertion source before its first activation has completed.  The first
    // activation sees pass/pass; the second sees fail/pass and must fail independently.
    arm_overlap(1, 1);
    @(posedge clk);
    #1;
    arm_overlap(0, 1);
    @(posedge clk);
    @(posedge clk);
    #1;
    `checkd(overlap_pass, 1);
    `checkd(overlap_fail, 0);
    @(posedge clk);
    #1;
    `checkd(overlap_pass, 1);
    `checkd(overlap_fail, 1);

    // Cover emits only the successful operand comparison.  Calling the same source twice in
    // one time slot also checks that simultaneous activations retain separate captured values.
    arm_cover(1, 1);
    arm_cover(1, 0);
    @(posedge clk);
    @(posedge clk);
    @(posedge clk);
    #1;
    `checkd(cover_hits, 1);

    // Asynchronous disable cancels both waiting operand processes and suppresses all actions.
    cancel = 0;
    arm_disabled();
    @(posedge clk);
    #1 cancel = 1;
    @(posedge clk);
    @(posedge clk);
    @(posedge clk);
    #1;
    `checkd(disabled_pass, 0);
    `checkd(disabled_fail, 0);

    // Cancellation must not poison a subsequent activation at the same source location.
    cancel = 0;
    arm_disabled();
    @(posedge clk);
    @(posedge clk);
    @(posedge clk);
    @(posedge clk);
    #1;
    `checkd(disabled_pass, 1);
    `checkd(disabled_fail, 0);

    // A property connective may itself be one operand.  These four activations cover vacuous
    // pass, ordinary pass, and failure in both operand positions without collapsing outcomes.
    arm_implication_operands(0, 0, 1, 0);
    arm_implication_operands(1, 0, 0, 0);
    arm_implication_operands(0, 0, 0, 0);
    arm_implication_operands(1, 1, 1, 1);
    arm_followed_operand(0, 0);
    // Property `or` short-circuits on either pass and reports failure only after both
    // operands fail.  Property `and` short-circuits on either failure and waits for both passes.
    // The left operands deliberately use both followed-by timing variants.
    arm_followed_or(0, 0, 0);
    arm_followed_or(0, 0, 1);
    arm_followed_or(1, 1, 0);
    arm_followed_or(1, 0, 0);
    arm_followed_and(0, 0, 1);
    arm_followed_and(1, 1, 1);
    arm_followed_and(1, 1, 0);
    arm_nested_binary(1);
    arm_nested_binary(0);
    // A first_match operand publishes one earliest result to the surrounding property
    // connective.  Two simultaneous activations must retain independent captured payload,
    // execute the selected match item once each, and compare against the later right result.
    arm_first_match_iff(1, 11);
    arm_first_match_iff(0, 29);
    repeat (5) @(posedge clk);
    #1;
    `checkd(implication_operand_pass, 2);
    `checkd(implication_operand_fail, 2);
    `checkd(followed_operand_pass, 1);
    `checkd(followed_operand_fail, 0);
    `checkd(followed_or_pass, 2);
    `checkd(followed_or_fail, 2);
    `checkd(followed_and_pass, 1);
    `checkd(followed_and_fail, 2);
    `checkd(nested_binary_pass, 1);
    `checkd(nested_binary_fail, 1);
    `checkd(first_match_item_hits, 2);
    `checkd(first_match_iff_pass, 1);
    `checkd(first_match_iff_fail, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
