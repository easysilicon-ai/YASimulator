// DESCRIPTION: Verilator: Per-attempt payload in bounded always implication consequences
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int cyc = 0;
  int overlap_pass = 0;
  int overlap_fail = 0;
  int external_saved = -1;
  int external_pass = 0;
  int external_fail = 0;
  int ordinary_pass = 0;
  int ordinary_fail = 0;
  int nonoverlap_pass = 0;
  int nonoverlap_fail = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int initialized_pass = 0;
  int initialized_fail = 0;
  int and_initialized_pass = 0;
  int and_initialized_fail = 0;
  int within_initialized_pass = 0;
  int within_initialized_fail = 0;
  int intersect_initialized_pass = 0;
  int intersect_initialized_fail = 0;
  int sequence_or_pass = 0;
  int sequence_or_fail = 0;
  bit disable_now = 0;

  // Adjacent starts retain independent automatic captures while the bounded-always branches
  // for both attempts overlap in time.
  property p_overlap;
    int saved;
    @(posedge clk) ((cyc inside {[1:2]}), saved = cyc) |->
        s_always [1:2] (cyc inside {[saved + 1 : saved + 2]});
  endproperty
  a_overlap: assert property (p_overlap) overlap_pass++;
  else overlap_fail++;

  // A match-item target may also be enclosing storage.  This was the original shape that the
  // static NFA rejected even though the bounded window itself is finite.
  a_external: assert property (@(posedge clk)
      ((cyc == 4), external_saved = cyc) |->
      s_always [1:2] (cyc inside {[external_saved + 1 : external_saved + 2]}))
      external_pass++;
  else external_fail++;

  // One false inner evaluation rejects the complete bounded-always property exactly once and
  // suppresses every later check in the window.
  property p_ordinary_fail;
    int saved;
    @(posedge clk) ((cyc == 7), saved = cyc) |->
        always [0:2] (cyc != saved + 1);
  endproperty
  a_ordinary_fail: assert property (p_ordinary_fail) ordinary_pass++;
  else ordinary_fail++;

  // Nonoverlapped implication starts the bounded window on the following assertion clock.
  property p_nonoverlap;
    int saved;
    @(posedge clk) ((cyc == 10), saved = cyc) |=>
        s_always [0:1] (cyc inside {[saved + 1 : saved + 2]});
  endproperty
  a_nonoverlap: assert property (p_nonoverlap) nonoverlap_pass++;
  else nonoverlap_fail++;

  // An asynchronous disable between assertion clocks cancels the suspended window without an
  // outcome and without allowing its later branches to resume.
  property p_disabled;
    int saved;
    @(posedge clk) disable iff (disable_now) ((cyc == 13), saved = cyc) |->
        s_always [1:3] (cyc inside {[saved + 1 : saved + 3]});
  endproperty
  a_disabled: assert property (p_disabled) disabled_pass++;
  else disabled_fail++;

  // A declaration initializer is evaluated once in each root attempt and remains private to
  // the implication consequence even without an antecedent match item.
  property p_initialized;
    int saved = cyc;
    @(posedge clk) (cyc == 16) |->
        s_always [1:2] (cyc inside {[saved + 1 : saved + 2]});
  endproperty
  a_initialized: assert property (p_initialized) initialized_pass++;
  else initialized_fail++;

  // A property declaration initializer without a match item still belongs to the root attempt.
  // Both bounded-window children and both sequence-and operands read that captured value.
  property p_and_initialized;
    int saved = cyc;
    @(posedge clk) (cyc == 16) |->
        s_always [0:1]
            (((cyc >= saved) ##1 cyc >= saved + 1) and
             ((cyc >= saved) ##2 cyc >= saved + 2));
  endproperty
  a_and_initialized: assert property (p_and_initialized) and_initialized_pass++;
  else and_initialized_fail++;

  property p_within_initialized;
    int saved = cyc;
    @(posedge clk) (cyc == 16) |->
        s_always [0:1]
            (((cyc >= saved) ##1 cyc >= saved + 1) within
             ((cyc >= saved) ##2 cyc >= saved + 2));
  endproperty
  a_within_initialized: assert property (p_within_initialized) within_initialized_pass++;
  else within_initialized_fail++;

  property p_intersect_initialized;
    int saved = cyc;
    @(posedge clk) (cyc == 16) |->
        s_always [0:1]
            (((cyc >= saved) ##[1:2] cyc >= saved + 2) intersect
             ((cyc >= saved) ##2 cyc >= saved + 2));
  endproperty
  a_intersect_initialized: assert property (p_intersect_initialized)
    intersect_initialized_pass++;
  else intersect_initialized_fail++;

  // A single-cycle antecedent can feed a bounded always whose children are finite sequence-or
  // searches. Offset 0 takes the left branch and offset 1 takes the right branch; both retain
  // their own endpoint capture while sharing the antecedent's root-attempt capture.
  property p_sequence_or_consequent;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc == 16), saved = cyc) |->
        s_always [0:1]
            (((cyc == saved, endpoint = cyc) ##1 cyc == endpoint + 1) or
             ((cyc == saved + 1, endpoint = cyc) ##2 cyc == endpoint + 2));
  endproperty
  a_sequence_or: assert property (p_sequence_or_consequent) sequence_or_pass++;
  else sequence_or_fail++;

  // End the simulation before the first requested window tick.  Only the matched antecedent is
  // pending: strong bounded always fails, while weak bounded always succeeds.
  property p_nested_strong_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        s_always [1:3] (cyc >= saved);
  endproperty
  assert property (p_nested_strong_eos)
    $display("NESTED_STRONG_EOS_PASS_BAD");
  else $display("NESTED_STRONG_EOS_FAIL");

  property p_nested_weak_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        always [1:3] (cyc >= saved);
  endproperty
  assert property (p_nested_weak_eos)
    $display("NESTED_WEAK_EOS_PASS");
  else $display("NESTED_WEAK_EOS_FAIL_BAD");

  // Multiple pending disjunction branches and window offsets still belong to one strong root
  // attempt at end of simulation, so exactly one user failure action is delivered.
  property p_nested_or_strong_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        s_always [0:1]
            (((cyc >= saved) ##2 cyc >= saved + 2) or
             ((cyc >= saved) ##3 cyc >= saved + 3));
  endproperty
  assert property (p_nested_or_strong_eos)
    $display("NESTED_OR_STRONG_EOS_PASS_BAD");
  else $display("NESTED_OR_STRONG_EOS_FAIL");

  // Multiple pending parallel operands and window offsets likewise form one strong root
  // attempt. End of simulation must publish exactly one user failure action, not one per
  // sequence-and branch or bounded-window child.
  property p_nested_and_strong_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        s_always [0:1]
            (((cyc >= saved) ##2 cyc >= saved + 2) and
             ((cyc >= saved) ##3 cyc >= saved + 3));
  endproperty
  assert property (p_nested_and_strong_eos)
    $display("NESTED_AND_STRONG_EOS_PASS_BAD");
  else $display("NESTED_AND_STRONG_EOS_FAIL");

  // Pending within placements and bounded-window children still form one strong root attempt.
  property p_nested_within_strong_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        s_always [0:1]
            (((cyc >= saved) ##1 cyc >= saved + 1) within
             ((cyc >= saved) ##3 cyc >= saved + 3));
  endproperty
  assert property (p_nested_within_strong_eos)
    $display("NESTED_WITHIN_STRONG_EOS_PASS_BAD");
  else $display("NESTED_WITHIN_STRONG_EOS_FAIL");

  // Pending intersect endpoint pairs likewise deliver one EOS action, not one per operand.
  property p_nested_intersect_strong_eos;
    int saved;
    @(posedge clk) ((cyc == 20), saved = cyc) |->
        s_always [0:1]
            (((cyc >= saved) ##2 cyc >= saved + 2) intersect
             ((cyc >= saved) ##3 cyc >= saved + 3));
  endproperty
  assert property (p_nested_intersect_strong_eos)
    $display("NESTED_INTERSECT_STRONG_EOS_PASS_BAD");
  else $display("NESTED_INTERSECT_STRONG_EOS_FAIL");

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 14) disable_now = 1;
    if (cyc == 15) disable_now = 0;
    if (cyc == 20) begin
      if (overlap_pass != 2 || overlap_fail != 0 || external_saved != 4
          || external_pass != 1 || external_fail != 0 || ordinary_pass != 0
          || ordinary_fail != 1 || nonoverlap_pass != 1 || nonoverlap_fail != 0
          || disabled_pass != 0 || disabled_fail != 0 || initialized_pass != 1
          || initialized_fail != 0 || and_initialized_pass != 1 || and_initialized_fail != 0
          || within_initialized_pass != 1 || within_initialized_fail != 0
          || intersect_initialized_pass != 1 || intersect_initialized_fail != 0
          || sequence_or_pass != 1 || sequence_or_fail != 0) begin
        $write("%%Error: overlap=%0d/%0d external=%0d/%0d/%0d ordinary=%0d/%0d nonoverlap=%0d/%0d disabled=%0d/%0d initialized=%0d/%0d and_initialized=%0d/%0d within_initialized=%0d/%0d intersect_initialized=%0d/%0d sequence_or=%0d/%0d\n",
               overlap_pass, overlap_fail, external_saved, external_pass, external_fail,
               ordinary_pass, ordinary_fail, nonoverlap_pass, nonoverlap_fail, disabled_pass,
               disabled_fail, initialized_pass, initialized_fail, and_initialized_pass,
               and_initialized_fail, within_initialized_pass, within_initialized_fail,
               intersect_initialized_pass, intersect_initialized_fail, sequence_or_pass,
               sequence_or_fail);
        $stop;
      end
    end
    if (cyc == 21) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end
endmodule
