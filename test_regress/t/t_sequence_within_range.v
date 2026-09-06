// DESCRIPTION: Verilator: Finite ranged sequence within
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

module t;
  bit clk = 0;
  int cyc = 0;
  int fixed_outer_hits = 0;
  int ranged_outer_hits = 0;
  int overlap_hits = 0;
  int cover_property_hits = 0;
  int pass_hits = 0;
  int nonoverlap_hits = 0;
  int antecedent_passes = 0;
  int antecedent_failures = 0;
  int antecedent_next_passes = 0;
  int antecedent_next_failures = 0;
  int antecedent_cover_hits = 0;
  int antecedent_killed_passes = 0;
  int antecedent_killed_failures = 0;
  int followed_passes = 0;
  int followed_failures = 0;
  int followed_next_passes = 0;
  int followed_next_failures = 0;
  int unbounded_fixed_outer_hits = 0;
  int unbounded_ranged_outer_hits = 0;
  int unbounded_nested_hits = 0;
  int unbounded_fail_hits = 0;
  int unbounded_canceled_hits = 0;
  int unbounded_antecedent_passes = 0;
  int unbounded_antecedent_failures = 0;
  int unbounded_followed_passes = 0;
  int unbounded_followed_failures = 0;
  int canceled_hits = 0;
  int fail_hits = 0;
  int payload_direct_calls = 0;
  int payload_direct_sum = 0;
  int payload_direct_hits = 0;
  int payload_consequent_calls = 0;
  int payload_consequent_sum = 0;
  int payload_consequent_hits = 0;
  int payload_antecedent_calls = 0;
  int payload_antecedent_sum = 0;
  int payload_antecedent_passes = 0;
  int payload_antecedent_failures = 0;
  int fixed_payload_calls = 0;
  int fixed_payload_hits = 0;

  function void record_payload_direct(input int value);
    payload_direct_calls++;
    payload_direct_sum += value;
  endfunction

  function void record_payload_consequent(input int value);
    payload_consequent_calls++;
    payload_consequent_sum += value;
  endfunction

  function void record_payload_antecedent(input int value);
    payload_antecedent_calls++;
    payload_antecedent_sum += value;
  endfunction

  function void record_fixed_payload();
    fixed_payload_calls++;
  endfunction

  always #1 clk = !clk;

  // Eight inner length/placement threads match this one outer window.  Each is
  // a distinct match of the within abbreviation even though all end together.
  cover sequence (@(posedge clk)
      (((cyc inside {[1 : 3]}) ##[1:3] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##5 (cyc == 6)))) fixed_outer_hits++;

  // The two outer endpoints pair with twelve matching inner placements.
  cover sequence (@(posedge clk)
      (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6})))) ranged_outer_hits++;

  // Two independent starts contribute eight placement matches.
  cover sequence (@(posedge clk)
      ((1'b1 ##[1:2] 1'b1) within
       ((cyc inside {1, 2}) ##[2:3] (cyc == 4)))) overlap_hits++;

  // A cover property consumes the earliest successful endpoint rather than
  // executing again for a later endpoint of the same property attempt.
  cover property (@(posedge clk)
      (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6})))) cover_property_hits++;

  // A property consequent consumes the first successful endpoint only.
  a_pass: assert property (@(posedge clk)
      (cyc == 1) |->
      (((cyc inside {[1 : 3]}) ##[1:3] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6})))) pass_hits++;

  // Nonoverlapped implication starts the within schedule on the next clock.
  a_nonoverlap: assert property (@(posedge clk)
      (cyc == 0) |=>
      (((cyc inside {[1 : 3]}) ##[1:3] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6})))) nonoverlap_hits++;

  // A within antecedent publishes all twelve placement matches. Each starts an
  // independent delayed consequent and retains a copy of the attempt local.
  property p_within_antecedent;
    int origin = cyc;
    @(posedge clk)
        (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
         ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) |->
        ##1 (origin == 1 && cyc == 6);
  endproperty

  a_within_antecedent: assert property (p_within_antecedent)
    antecedent_passes++;
  else antecedent_failures++;

  // Nonoverlapped implication advances each published endpoint independently.
  a_within_antecedent_next: assert property (@(posedge clk)
      (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) |=>
      (cyc inside {6, 7}))
    antecedent_next_passes++;
  else antecedent_next_failures++;

  // Cover property records each nonvacuous consequent outcome, not just the
  // earliest antecedent endpoint and not the vacuous starts.
  cover property (@(posedge clk)
      (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) |-> 1'b1)
    antecedent_cover_hits++;

  // A disable between an antecedent endpoint and its delayed consequent kills
  // the endpoint-owned child process as well as the producer still searching.
  a_within_antecedent_killed: assert property (@(posedge clk) disable iff (cyc == 6)
      (((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) |->
      ##2 1'b0)
    antecedent_killed_passes++;
  else antecedent_killed_failures++;

  property p_within_followed;
    int origin = cyc;
    @(posedge clk) (cyc == 1) |->
        ((((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
          ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) #-#
         ##1 (origin == 1 && cyc == 6));
  endproperty

  // A followed-by within antecedent has nonvacuous failure semantics, while
  // still publishing every outer endpoint into an independent consequent.
  a_within_followed: assert property (p_within_followed)
    followed_passes++;
  else followed_failures++;

  a_within_followed_next: assert property (@(posedge clk)
      (cyc == 1) |->
      ((((cyc inside {[1 : 3]}) ##[1:2] (cyc inside {[2 : 5]})) within
        ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) #=#
       (cyc inside {6, 7})))
    followed_next_passes++;
  else followed_next_failures++;

  // An unbounded inner delay is still a finite within problem when the outer window has a
  // finite endpoint. Only inner lengths that can fit before that endpoint are materialized.
  cover sequence (@(posedge clk)
      (((cyc == 2) ##[1:$] (cyc == 5)) within
       ((cyc == 1) ##5 (cyc == 6)))) unbounded_fixed_outer_hits++;

  // Every truncated inner length is a distinct match at its enclosing outer endpoint.
  cover sequence (@(posedge clk)
      (((cyc == 1) ##[1:$] 1'b1) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6})))) unbounded_ranged_outer_hits++;

  // Fixed prefixes and suffixes around the unbounded delay contribute to its minimum length;
  // pinning only the variable delay must still place every check on the correct sampled tick.
  cover sequence (@(posedge clk)
      ((((cyc == 1) ##1 (cyc == 2)) ##[1:$] ((cyc == 5) ##1 (cyc == 6))) within
       ((cyc == 1) ##6 (cyc == 7)))) unbounded_nested_hits++;

  // Exhaustion and asynchronous cancellation use the same bounded schedule as finite inner
  // ranges; the syntactically unbounded tail cannot outlive its enclosing outer window.
  a_unbounded_fail: assert property (@(posedge clk)
      (cyc == 8) |->
      (((cyc == 8) ##[1:$] 1'b0) within
       ((cyc == 8) ##3 1'b1))) else unbounded_fail_hits++;

  cover property (@(posedge clk) disable iff (cyc == 10)
      (((cyc == 8) ##[1:$] 1'b1) within
       ((cyc == 8) ##3 1'b1))) unbounded_canceled_hits++;

  // All nine finite inner/outer match pairs remain distinct when consumed by implication.
  a_unbounded_antecedent: assert property (@(posedge clk)
      (((cyc == 1) ##[1:$] 1'b1) within
       ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) |=>
      (cyc inside {6, 7}))
    unbounded_antecedent_passes++;
  else unbounded_antecedent_failures++;

  // Followed-by also starts one nonoverlapped consequence per finite outer endpoint. The outer
  // implication prevents unrelated clock starts from exercising followed-by failure polarity.
  a_unbounded_followed: assert property (@(posedge clk)
      (cyc == 1) |->
      ((((cyc == 1) ##[1:$] 1'b1) within
        ((cyc == 1) ##[4:5] (cyc inside {5, 6}))) #=#
       (cyc inside {6, 7})))
    unbounded_followed_passes++;
  else unbounded_followed_failures++;

  // disable iff cancels every pending outer endpoint and its inner placements.
  cover property (@(posedge clk) disable iff (cyc == 10)
      (((cyc inside {[8 : 10]}) ##[1:2] 1'b1) within
       ((cyc == 8) ##[4:5] 1'b1))) canceled_hits++;

  // Exhausting every finite outer endpoint produces one property failure.
  a_fail: assert property (@(posedge clk)
      (cyc == 8) |->
      (((cyc inside {[8 : 9]}) ##[1:2] 1'b0) within
       ((cyc == 8) ##[3:4] 1'b1))) else fail_hits++;

  // Every realized inner length and placement owns an independent property-local payload.
  // Three inner threads fit the fixed outer window: length two at offsets zero and one, plus
  // length three at offset zero. Their endpoint match items observe saved values 1, 2, and 1.
  // Sharing one local slot would leave only the second thread matched after the cycle-2 write.
  property p_within_payload_direct;
    int saved;
    @(posedge clk)
        (((1'b1, saved = cyc) ##[2:3]
              (((cyc == saved + 2) || (cyc == saved + 3)),
               record_payload_direct(saved))) within
         ((cyc == 1) ##3 (cyc == 4)));
  endproperty

  c_within_payload_direct: cover property (p_within_payload_direct)
      payload_direct_hits++;

  // The same branch-private payload model applies when within is an implication consequent.
  // The antecedent prevents unrelated assertion-clock starts from executing its match items.
  property p_within_payload_consequent;
    int saved;
    @(posedge clk) (cyc == 6) |->
        (((1'b1, saved = cyc) ##[2:3]
              (((cyc == saved + 2) || (cyc == saved + 3)),
               record_payload_consequent(saved))) within
         ((cyc == 6) ##3 (cyc == 9)));
  endproperty

  c_within_payload_consequent: cover property (p_within_payload_consequent)
      payload_consequent_hits++;

  // Three matching inner threads at the same outer endpoint remain three antecedent matches.
  // Each consequent receives the local value of its originating inner placement.
  property p_within_payload_antecedent;
    int saved;
    @(posedge clk)
        (((1'b1, saved = cyc) ##[2:3]
              ((cyc == saved + 2) || (cyc == saved + 3))) within
         ((cyc == 11) ##3 (cyc == 14))) |->
            ##1 ((cyc == 15), record_payload_antecedent(saved));
  endproperty

  a_within_payload_antecedent: assert property (p_within_payload_antecedent)
    payload_antecedent_passes++;
  else payload_antecedent_failures++;

  // Match items require an automatic placement frame even when both operand
  // lengths are fixed and the static payload-free NFA would otherwise suffice.
  property p_within_fixed_payload;
    int saved;
    @(posedge clk)
        (((cyc == 7, saved = cyc, record_fixed_payload()) ##1 (cyc == saved + 1)) within
         ((cyc == 7) ##1 (cyc == 8)));
  endproperty

  cover property (p_within_fixed_payload) fixed_payload_hits++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 16) begin
      `checkd(fixed_outer_hits, 8);
      `checkd(ranged_outer_hits, 12);
      `checkd(overlap_hits, 8);
      `checkd(cover_property_hits, 1);
      `checkd(pass_hits, 1);
      `checkd(nonoverlap_hits, 1);
      `checkd(antecedent_passes, 6);
      `checkd(antecedent_failures, 6);
      `checkd(antecedent_next_passes, 12);
      `checkd(antecedent_next_failures, 0);
      `checkd(antecedent_cover_hits, 12);
      `checkd(antecedent_killed_passes, 0);
      `checkd(antecedent_killed_failures, 0);
      `checkd(followed_passes, 6);
      `checkd(followed_failures, 6);
      `checkd(followed_next_passes, 12);
      `checkd(followed_next_failures, 0);
      `checkd(unbounded_fixed_outer_hits, 1);
      `checkd(unbounded_ranged_outer_hits, 9);
      `checkd(unbounded_nested_hits, 1);
      `checkd(unbounded_fail_hits, 1);
      `checkd(unbounded_canceled_hits, 0);
      `checkd(unbounded_antecedent_passes, 9);
      `checkd(unbounded_antecedent_failures, 0);
      `checkd(unbounded_followed_passes, 9);
      `checkd(unbounded_followed_failures, 0);
      `checkd(canceled_hits, 0);
      `checkd(fail_hits, 1);
      `checkd(payload_direct_calls, 3);
      `checkd(payload_direct_sum, 4);
      `checkd(payload_direct_hits, 1);
      `checkd(payload_consequent_calls, 3);
      `checkd(payload_consequent_sum, 19);
      `checkd(payload_consequent_hits, 1);
      `checkd(payload_antecedent_calls, 3);
      `checkd(payload_antecedent_sum, 34);
      `checkd(payload_antecedent_passes, 3);
      `checkd(payload_antecedent_failures, 0);
      `checkd(fixed_payload_calls, 1);
      `checkd(fixed_payload_hits, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
