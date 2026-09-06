// DESCRIPTION: Verilator: unbounded repetition of a multi-cycle sequence
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0)
// verilog_format: on

module t (
    input clk
);

  int cyc = 0;
  wire rep_a = cyc == 1 || cyc == 3 || cyc == 5 || cyc == 7;
  wire rep_b = cyc == 2 || cyc == 4 || cyc == 6 || cyc == 8;
  wire range_a = cyc <= 4;
  wire range_b = cyc <= 6;
  wire disable_stream = cyc == 6;

  int direct_pass = 0;
  int direct_fail = 0;
  int consequent_pass = 0;
  int consequent_fail = 0;
  int late_fail = 0;
  int antecedent_pass = 0;
  int antecedent_fail = 0;
  int next_pass = 0;
  int next_fail = 0;
  int cover_hits = 0;
  int payload_pass = 0;
  int payload_fail = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int range_direct_pass = 0;
  int range_direct_fail = 0;
  int range_cover_hits = 0;
  int range_antecedent_pass = 0;
  int range_antecedent_fail = 0;
  int range_next_pass = 0;
  int range_next_fail = 0;
  int range_mixed_pass = 0;
  int range_mixed_fail = 0;
  int range_sequence_hits = 0;
  int range_payload_pass = 0;
  int range_payload_fail = 0;
  int range_disabled_pass = 0;
  int range_disabled_fail = 0;
  int range_consequence_pass = 0;
  int range_consequence_fail = 0;
  int range_consequence_exhaust_pass = 0;
  int range_consequence_exhaust_fail = 0;
  int and_consequence_pass = 0;
  int and_consequence_fail = 0;
  int and_payload_pass = 0;
  int and_payload_fail = 0;
  int intersect_consequence_pass = 0;
  int intersect_consequence_fail = 0;
  int within_consequence_pass = 0;
  int within_consequence_fail = 0;
  int nested_and_consequence_pass = 0;
  int nested_and_consequence_fail = 0;
  int nested_and_cover_hits = 0;
  int nested_intersect_consequence_pass = 0;
  int nested_intersect_consequence_fail = 0;
  int nested_intersect_cover_hits = 0;
  int nested_within_consequence_pass = 0;
  int nested_within_consequence_fail = 0;
  int nested_within_source_calls = 0;
  int nested_within_cover_hits = 0;

  function void record_nested_within();
    nested_within_source_calls++;
  endfunction

  initial $assertvacuousoff;

  // Starts 1, 3, and 5 reach the first legal endpoint.  A direct sequence property consumes
  // that earliest endpoint once; it does not report all longer matches of the same attempt.
  a_direct: assert property (@(posedge clk) (rep_a ##1 rep_b) [*2:$])
    direct_pass++;
  else
    direct_fail++;

  // An implication consequent has the same first-success policy.  Its single active attempt
  // completes after the second operand instance at cycle 4.
  a_consequent: assert property (@(posedge clk) cyc == 1 |-> (rep_a ##1 rep_b) [*2:$])
    consequent_pass++;
  else
    consequent_fail++;

  // This attempt completes one operand instance and then rejects the second at cycle 9.
  a_late_failure: assert property (@(posedge clk) cyc == 7 |-> (rep_a ##1 rep_b) [*2:$]);
  else
    late_fail++;

  // An implication antecedent publishes every endpoint.  Starts 1, 3, and 5 contribute three,
  // two, and one endpoints respectively.
  a_antecedent: assert property (@(posedge clk) (rep_a ##1 rep_b) [*2:$] |-> 1'b1)
    antecedent_pass++;
  else
    antecedent_fail++;

  a_next: assert property (@(posedge clk) (rep_a ##1 rep_b) [*2:$] |=> 1'b1)
    next_pass++;
  else
    next_fail++;

  // A cover sequence also publishes all six endpoints rather than resolving after the first.
  c_all_endpoints: cover sequence (@(posedge clk) (rep_a ##1 rep_b) [*2:$])
    cover_hits++;

  // Each overlapping attempt accumulates match-item payload across operand instances.  Every
  // published endpoint snapshots the current payload before a later repetition mutates it.
  property p_payload;
    int origin = cyc;
    int saved = 0;
    int repetitions = 0;
    ((rep_a, saved = saved + cyc) ##1 (rep_b, repetitions = repetitions + 1)) [*2:$]
        |-> repetitions >= 2
            && saved == repetitions * origin + repetitions * (repetitions - 1);
  endproperty

  a_payload: assert property (@(posedge clk) p_payload)
    payload_pass++;
  else
    payload_fail++;

  // disable iff at cycle 6 cancels the producers started at cycles 1 and 3 before publishing
  // their cycle-6 endpoints.  Only the cycle-4 endpoint survives.
  a_disable: assert property (@(posedge clk) disable iff (disable_stream)
                              (rep_a ##1 rep_b) [*2:$] |-> 1'b1)
    disabled_pass++;
  else
    disabled_fail++;

  // A direct property is also an existential consumer.  Its repeated operand may have a
  // finite endpoint range: exact-minimum path expansion is sufficient because any longer
  // repetition necessarily contains an earlier minimum-count endpoint.  Starts 0, 1, and 2
  // complete; the remaining sampled starts exhaust all four exact-two endpoint paths.
  a_range_direct: assert property (@(posedge clk) (range_a ##[1:2] range_b) [*2:$])
    range_direct_pass++;
  else
    range_direct_fail++;

  c_range_property: cover property (@(posedge clk) (range_a ##[1:2] range_b) [*2:$])
    range_cover_hits++;

  // An antecedent and cover sequence must retain every branch of every repetition.  Starts
  // 0, 1, and 2 publish 6, 4, and 2 endpoints; several pairs complete on the same clock tick and
  // therefore also check multiplicity rather than only the set of active NFA states.
  a_range_antecedent: assert property (@(posedge clk)
                                       (range_a ##[1:2] range_b) [*2:$] |-> 1'b1)
    range_antecedent_pass++;
  else
    range_antecedent_fail++;

  a_range_next: assert property (@(posedge clk)
                                 (range_a ##[1:2] range_b) [*2:$] |=> 1'b1)
    range_next_pass++;
  else
    range_next_fail++;

  // The five endpoints sampled at cycle 5 fail independently; the other seven pass.  This
  // distinguishes endpoint publication from an OR-reduced one-bit property result.
  a_range_mixed: assert property (@(posedge clk)
                                  (range_a ##[1:2] range_b) [*2:$] |-> cyc != 5)
    range_mixed_pass++;
  else
    range_mixed_fail++;

  c_range_sequence: cover sequence (@(posedge clk) (range_a ##[1:2] range_b) [*2:$])
    range_sequence_hits++;

  // Every branch starts with the same incoming property frame, then owns its writes.  `saved`
  // records the start clock of each operand instance, so a shared or late-copied frame changes
  // the value even when all Boolean sequence items match.
  property p_range_payload;
    int origin = cyc;
    int saved = 0;
    int repetitions = 0;
    ((range_a, saved = saved * 10 + cyc) ##[1:2]
        (range_b, repetitions = repetitions + 1)) [*2:$]
        |-> (repetitions == 2
             && (saved == origin * 11 + 2 || saved == origin * 11 + 3))
            || (repetitions == 3 && origin == 0 && saved == 24);
  endproperty

  a_range_payload: assert property (@(posedge clk) p_range_payload)
    range_payload_pass++;
  else
    range_payload_fail++;

  // The NBA that changes cyc from 5 to 6 raises the asynchronous disable before Observed, so
  // endpoints sampled in that same time slot are canceled too.  Only the four endpoints
  // sampled at cycles 3 and 4 remain visible.
  a_range_disable: assert property (@(posedge clk) disable iff (disable_stream)
                                    (range_a ##[1:2] range_b) [*2:$] |-> 1'b1)
    range_disabled_pass++;
  else
    range_disabled_fail++;

  // Every antecedent endpoint owns one existential consequence attempt.  The first property
  // succeeds on its earliest consequence endpoint, while the second reports exactly one
  // failure only after both candidate endpoints reject.  Same-tick antecedent multiplicity
  // must therefore produce twelve independent consequence outcomes in both cases.
  a_range_consequence: assert property (@(posedge clk)
                                        (range_a ##[1:2] range_b) [*2:$]
                                        |-> 1'b1 ##[1:2] 1'b1)
    range_consequence_pass++;
  else
    range_consequence_fail++;

  a_range_consequence_exhaust: assert property (@(posedge clk)
                                                 (range_a ##[1:2] range_b) [*2:$]
                                                 |-> 1'b1 ##[1:2] 1'b0)
    range_consequence_exhaust_pass++;
  else
    range_consequence_exhaust_fail++;

  // The endpoint continuation may be nonlinear.  Its operands are evaluated independently,
  // then the conjunction resolves once at the later operand endpoint for every antecedent
  // token.  A shared continuation state would collapse the five same-tick starts.
  a_and_consequence: assert property (@(posedge clk)
                                      (range_a ##[1:2] range_b) [*2:$]
                                      |-> (1'b1 and (1'b1 ##1 1'b1)))
    and_consequence_pass++;
  else
    and_consequence_fail++;

  property p_and_payload;
    int saved = 0;
    ((range_a, saved = cyc) ##[1:2] range_b) [*2:$]
        |-> ((saved <= cyc) and (1'b1 ##1 saved < cyc));
  endproperty

  a_and_payload: assert property (@(posedge clk) p_and_payload)
    and_payload_pass++;
  else
    and_payload_fail++;

  // Intersect retains only the common length-two endpoint.  Within consumes the earliest
  // enclosing endpoint that contains its length-one inner match.  Both are independent
  // continuation attempts for all twelve published antecedent tokens.
  a_intersect_consequence: assert property (@(posedge clk)
                                            (range_a ##[1:2] range_b) [*2:$]
                                            |-> ((1'b1 ##[1:2] 1'b1) intersect
                                                 (1'b1 ##[2:3] 1'b1)))
    intersect_consequence_pass++;
  else
    intersect_consequence_fail++;

  a_within_consequence: assert property (@(posedge clk)
                                         (range_a ##[1:2] range_b) [*2:$]
                                         |-> ((1'b1 ##1 1'b1) within
                                              (1'b1 ##[1:2] 1'b1)))
    within_consequence_pass++;
  else
    within_consequence_fail++;

  // Each conjunction operand may itself contain several finite range sites.  Four left paths
  // combine with the fixed right path, but the ordinary property consequence still resolves
  // exactly once at its earliest successful endpoint for each antecedent token.
  a_nested_and_consequence: assert property (@(posedge clk)
                                             (range_a ##[1:2] range_b) [*2:$]
                                             |-> (((1'b1 ##[1:2] 1'b1) ##[1:2] 1'b1)
                                                  and (1'b1 ##1 1'b1)))
    nested_and_consequence_pass++;
  else
    nested_and_consequence_fail++;

  // Four left endpoint paths and two right endpoint paths form eight conjunction matches.
  // Several pairs share the same ending tick, so an OR-reduced endpoint bit would undercount.
  c_nested_and: cover sequence (@(posedge clk)
                                ((((cyc == 0) ##[1:2] 1'b1) ##[1:2] 1'b1)
                                 and ((cyc == 0) ##[1:2] 1'b1)))
    nested_and_cover_hits++;

  // The left operand has endpoint paths 2, 3, 3, and 4; the right has 1 through 4.  Their four
  // equal-endpoint pairs include two distinct matches at endpoint 3.  A property consequence
  // consumes the earliest pair once, while cover sequence publishes all four pairs.
  a_nested_intersect_consequence: assert property (
      @(posedge clk) (range_a ##[1:2] range_b) [*2:$]
      |-> (((1'b1 ##[1:2] 1'b1) ##[1:2] 1'b1) intersect (1'b1 ##[1:4] 1'b1)))
    nested_intersect_consequence_pass++;
  else
    nested_intersect_consequence_fail++;

  c_nested_intersect: cover sequence (
      @(posedge clk) (((cyc == 0) ##[1:2] 1'b1) ##[1:2] 1'b1)
      intersect ((cyc == 0) ##[1:4] 1'b1))
    nested_intersect_cover_hits++;

  // The inner and outer operands may both contain several finite range sites.  Inner endpoint
  // paths 2, 3, 3, and 4 have 1, 4, and 8 legal placements in outer endpoint paths 2, 3, and 4.
  // The ordinary consequence resolves once, while the match-item cover preserves all thirteen
  // placement frames, including duplicate paths that finish on the same tick.
  a_nested_within_consequence: assert property (
      @(posedge clk) (range_a ##[1:2] range_b) [*2:$]
      |-> ((((1'b1 ##[1:2] 1'b1) ##[1:2] 1'b1) within (1'b1 ##[2:4] 1'b1))))
    nested_within_consequence_pass++;
  else
    nested_within_consequence_fail++;

  c_nested_within: cover sequence (
      @(posedge clk) ((((1'b1) ##[1:2] 1'b1) ##[1:2] 1'b1,
                        record_nested_within()) within ((cyc == 0) ##[2:4] 1'b1)))
    nested_within_cover_hits++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 12) begin
      `checkd(direct_pass, 3);
      `checkd(direct_fail, 9);
      `checkd(consequent_pass, 1);
      `checkd(consequent_fail, 0);
      `checkd(late_fail, 1);
      `checkd(antecedent_pass, 6);
      `checkd(antecedent_fail, 0);
      `checkd(next_pass, 6);
      `checkd(next_fail, 0);
      `checkd(cover_hits, 6);
      `checkd(payload_pass, 6);
      `checkd(payload_fail, 0);
      `checkd(disabled_pass, 1);
      `checkd(disabled_fail, 0);
      `checkd(range_direct_pass, 3);
      `checkd(range_direct_fail, 9);
      `checkd(range_cover_hits, 3);
      `checkd(range_antecedent_pass, 12);
      `checkd(range_antecedent_fail, 0);
      `checkd(range_next_pass, 12);
      `checkd(range_next_fail, 0);
      `checkd(range_mixed_pass, 7);
      `checkd(range_mixed_fail, 5);
      `checkd(range_sequence_hits, 12);
      `checkd(range_payload_pass, 12);
      `checkd(range_payload_fail, 0);
      `checkd(range_disabled_pass, 4);
      `checkd(range_disabled_fail, 0);
      `checkd(range_consequence_pass, 12);
      `checkd(range_consequence_fail, 0);
      `checkd(range_consequence_exhaust_pass, 0);
      `checkd(range_consequence_exhaust_fail, 12);
      `checkd(and_consequence_pass, 12);
      `checkd(and_consequence_fail, 0);
      `checkd(and_payload_pass, 12);
      `checkd(and_payload_fail, 0);
      `checkd(intersect_consequence_pass, 12);
      `checkd(intersect_consequence_fail, 0);
      `checkd(within_consequence_pass, 12);
      `checkd(within_consequence_fail, 0);
      `checkd(nested_and_consequence_pass, 12);
      `checkd(nested_and_consequence_fail, 0);
      `checkd(nested_and_cover_hits, 8);
      `checkd(nested_intersect_consequence_pass, 12);
      `checkd(nested_intersect_consequence_fail, 0);
      `checkd(nested_intersect_cover_hits, 4);
      `checkd(nested_within_consequence_pass, 12);
      `checkd(nested_within_consequence_fail, 0);
      `checkd(nested_within_source_calls, 13);
      `checkd(nested_within_cover_hits, 13);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
