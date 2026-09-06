// DESCRIPTION: Verilator: Fixed-length sequence antecedent of followed-by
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
    input bit clk
);
  int cyc = 0;
  int overlap_pass = 0;
  int overlap_fail = 0;
  int antecedent_fail = 0;
  int nonoverlap_pass = 0;
  int nonoverlap_fail = 0;
  int range_overlap_pass = 0;
  int range_overlap_fail = 0;
  int range_nonoverlap_pass = 0;
  int range_nonoverlap_fail = 0;
  int range_antecedent_fail = 0;
  int range_payload_pass = 0;
  int range_payload_fail = 0;
  int or_overlap_pass = 0;
  int or_overlap_fail = 0;
  int or_nonoverlap_pass = 0;
  int or_nonoverlap_fail = 0;
  int or_nonoverlap_cycle_sum = 0;
  int or_exhaust_fail = 0;
  int or_nested_pass = 0;
  int or_nested_fail = 0;
  int or_payload_pass = 0;
  int or_payload_fail = 0;
  int goto_exact_pass = 0;
  int goto_exact_fail = 0;
  int goto_range_pass = 0;
  int goto_range_fail = 0;
  int goto_nonoverlap_pass = 0;
  int goto_nonoverlap_fail = 0;
  int noncons_pass = 0;
  int noncons_fail = 0;
  int cons_range_pass = 0;
  int cons_range_fail = 0;
  int cons_reject_pass = 0;
  int cons_reject_fail = 0;
  int goto_payload_pass = 0;
  int goto_payload_fail = 0;
  int bare_goto_pass = 0;
  int bare_goto_fail = 0;
  int multirep_pass = 0;
  int multirep_fail = 0;
  int multirep_next_pass = 0;
  int multirep_next_fail = 0;
  int multirep_range_pass = 0;
  int multirep_range_fail = 0;
  int multirep_reject_pass = 0;
  int multirep_reject_fail = 0;
  int throughout_mixed_pass = 0;
  int throughout_mixed_fail = 0;
  int throughout_partial_pass = 0;
  int throughout_partial_fail = 0;
  int throughout_nonoverlap_pass = 0;
  int throughout_nonoverlap_fail = 0;
  int throughout_nonoverlap_fail_cycle_sum = 0;
  int throughout_payload_pass = 0;
  int throughout_payload_fail = 0;
  int throughout_reject_pass = 0;
  int throughout_reject_fail = 0;

  initial $assertvacuousoff;

  // A fixed two-tick sequence is a legal left operand of #-#.  The consequent starts at the
  // sequence endpoint, not at the assertion-attempt start.
  a_overlap_pass: assert property (@(posedge clk)
                                   (cyc == 1) |->
                                   (((cyc == 1) ##1 (cyc == 2)) #-# (cyc == 2)))
      overlap_pass++;
  else overlap_fail++;

  // Missing a required step in the sequence antecedent is a non-vacuous followed-by failure.
  a_antecedent_fail: assert property (@(posedge clk)
                                      (cyc == 4) |->
                                      (((cyc == 4) ##1 1'b0) #-# 1'b1))
      $stop;
  else antecedent_fail++;

  // #=# starts the consequent one assertion-clock tick after the sequence endpoint.
  a_nonoverlap_pass: assert property (@(posedge clk)
                                      (cyc == 7) |->
                                      (((cyc == 7) ##1 (cyc == 8)) #=# (cyc == 9)))
      nonoverlap_pass++;
  else nonoverlap_fail++;

  // A successful sequence antecedent still fails when the delayed consequent is false.
  a_nonoverlap_fail: assert property (@(posedge clk)
                                      (cyc == 10) |->
                                      (((cyc == 10) ##1 (cyc == 11)) #=# 1'b0))
      $stop;
  else nonoverlap_fail++;

  // Every finite ranged antecedent endpoint starts an independent #-#
  // consequent. The first endpoint passes and the second endpoint fails.
  a_range_overlap: assert property (@(posedge clk)
                                    (cyc == 1) |->
                                    (((cyc == 1) ##[1:2] 1'b1) #-# (cyc == 2)))
      range_overlap_pass++;
  else range_overlap_fail++;

  // #=# advances each of the two endpoints independently.
  a_range_nonoverlap: assert property (@(posedge clk)
                                       (cyc == 4) |->
                                       (((cyc == 4) ##[1:2] 1'b1) #=#
                                        (cyc inside {6, 7})))
      range_nonoverlap_pass++;
  else range_nonoverlap_fail++;

  // Once all finite antecedent candidates reject, followed-by fails once;
  // unlike implication this is not a vacuous success.
  a_range_antecedent_fail: assert property (@(posedge clk)
                                            (cyc == 7) |->
                                            (((cyc == 7) ##[1:2] 1'b0) #-# 1'b1))
      $stop;
  else range_antecedent_fail++;

  property p_range_payload;
    int origin;
    int endpoint;
    @(posedge clk) (cyc == 10) |->
        (((cyc == 10, origin = cyc) ##[1:2] (1'b1, endpoint = cyc)) #-#
         ##1 (origin == 10 && cyc == endpoint + 1));
  endproperty

  // Match-item values are copied into each endpoint-owned consequent frame.
  a_range_payload: assert property (p_range_payload)
      range_payload_pass++;
  else range_payload_fail++;

  // Sequence-or is an endpoint producer: two branches ending together still start two
  // independent overlapped followed-by consequences.
  a_or_overlap: assert property (@(posedge clk) disable iff (cyc < 1 || cyc > 2)
                                 (((cyc == 1) ##1 (cyc == 2)) or
                                  ((cyc == 1) ##1 (cyc == 2))) #-# (cyc == 2))
      or_overlap_pass++;
  else or_overlap_fail++;

  // Unequal branch endpoints independently apply the nonoverlapped handoff.
  a_or_nonoverlap: assert property (@(posedge clk) disable iff (cyc < 4 || cyc > 8)
                                    (((cyc == 4) ##1 1'b1) or
                                     ((cyc == 4) ##2 1'b1)) #=#
                                    1'b1)
      begin
        or_nonoverlap_pass++;
        or_nonoverlap_cycle_sum += cyc;
      end
  else or_nonoverlap_fail++;

  // Individual branch rejection is silent. Followed-by fails once only when all branches
  // reject and the sequence-or has no endpoint.
  a_or_exhaust: assert property (@(posedge clk) disable iff (cyc < 7 || cyc > 9)
                                 (((cyc == 7) ##1 1'b0) or
                                  ((cyc == 7) ##2 1'b0)) #-# 1'b1)
      $stop;
  else or_exhaust_fail++;

  // The same producer remains valid when the followed-by is reached through an outer
  // implication continuation.
  a_or_nested: assert property (@(posedge clk)
                                (cyc == 10) |->
                                ((((cyc == 10) ##1 1'b1) or
                                  ((cyc == 10) ##2 1'b1)) #-#
                                 (cyc inside {11, 12})))
      or_nested_pass++;
  else or_nested_fail++;

  property p_or_payload;
    int branch_tag;
    @(posedge clk) disable iff (cyc < 13 || cyc > 14)
        (((cyc == 13) ##1 (1'b1, branch_tag = 11)) or
         ((cyc == 13) ##1 (1'b1, branch_tag = 22))) #-#
        (branch_tag inside {11, 22});
  endproperty

  // Simultaneous branches must not overwrite one shared property-local payload.
  a_or_payload: assert property (p_or_payload)
      or_payload_pass++;
  else or_payload_fail++;

  // A goto antecedent starts after the followed-by attempt tick. The first occurrence is one
  // endpoint and starts its overlapped consequence on that same assertion clock.
  a_goto_exact: assert property (@(posedge clk)
                                 (cyc == 1) |-> (((cyc == 2)[->1]) #-# (cyc == 2)))
      goto_exact_pass++;
  else goto_exact_fail++;

  // A ranged goto antecedent publishes an endpoint for every accepted occurrence count.
  // The first consequence passes at cycle 2 and the second fails at cycle 4.
  a_goto_range: assert property (@(posedge clk)
                                 (cyc == 1) |->
                                 (((cyc inside {2, 4})[->1:2]) #-# (cyc == 2)))
      goto_range_pass++;
  else goto_range_fail++;

  // The nonoverlapped form advances exactly one assertion clock after the occurrence endpoint.
  a_goto_nonoverlap: assert property (@(posedge clk)
                                      (cyc == 5) |->
                                      (((cyc == 6)[->1]) #=# (cyc == 7)))
      goto_nonoverlap_pass++;
  else goto_nonoverlap_fail++;

  // [=1] has one endpoint at its occurrence and another for every trailing !expr tick. A second
  // occurrence ends the finite repetition without creating an additional endpoint.
  a_noncons: assert property (@(posedge clk)
                              (cyc == 8) |->
                              (((cyc inside {9, 11})[=1]) #-# (cyc inside {9, 10})))
      noncons_pass++;
  else noncons_fail++;

  // Consecutive repetition also publishes all legal endpoints to followed-by.
  a_cons_range: assert property (@(posedge clk)
                                 (cyc == 12) |->
                                 (((cyc inside {12, 13})[*1:2]) #-#
                                  (cyc inside {12, 13})))
      cons_range_pass++;
  else cons_range_fail++;

  // Rejecting before the minimum consecutive count is a nonvacuous followed-by failure.
  a_cons_reject: assert property (@(posedge clk)
                                  (cyc == 15) |-> (((cyc == 15)[*2]) #-# 1'b1))
      cons_reject_pass++;
  else cons_reject_fail++;

  property p_goto_payload;
    int endpoint;
    @(posedge clk) (cyc == 1) |->
        (((cyc == 2, endpoint = cyc)[->1]) #-# (endpoint == 2 && cyc == endpoint));
  endproperty

  // The match item belongs to the accepted occurrence and its local value survives in that
  // endpoint's independent consequence frame.
  a_goto_payload: assert property (p_goto_payload)
      goto_payload_pass++;
  else goto_payload_fail++;

  // The direct property form is process-owned as a whole. The cycle-1 attempt waits for the
  // cycle-2 occurrence, while the cycle-2 attempt consumes that occurrence on its own start tick.
  // The disable window cancels the later pending start.
  a_bare_goto: assert property (@(posedge clk) disable iff (cyc < 1 || cyc > 3)
                                ((cyc == 2)[->1]) #-# (cyc == 2))
      bare_goto_pass++;
  else bare_goto_fail++;

  // Repetition applies to the complete two-tick operand.  The two realizations occupy cycles
  // 1:2 and 3:4, and the overlapped followed-by consequence starts at the final endpoint.
  a_multirep: assert property (@(posedge clk)
                               (cyc == 1) |->
                               ((((cyc inside {1, 3}) ##1 (cyc inside {2, 4}))[*2])
                                #-# (cyc == 4)))
      multirep_pass++;
  else multirep_fail++;

  // #=# advances from the final repeated-operand endpoint, not from the first realization.
  a_multirep_next: assert property (@(posedge clk)
                                    (cyc == 1) |->
                                    ((((cyc inside {1, 3}) ##1 (cyc inside {2, 4}))[*2])
                                     #=# (cyc == 5)))
      multirep_next_pass++;
  else multirep_next_fail++;

  // A ranged repetition has an endpoint after one realization and another after two.  Each
  // endpoint starts an independent followed-by consequence.
  a_multirep_range: assert property (@(posedge clk)
                                     (cyc == 6) |->
                                     ((((cyc inside {6, 8}) ##1 (cyc inside {7, 9}))[*1:2])
                                      #-# (cyc == 7)))
      multirep_range_pass++;
  else multirep_range_fail++;

  // Rejection in the first multi-cycle operand makes the followed-by antecedent fail once.
  a_multirep_reject: assert property (@(posedge clk)
                                      (cyc == 10) |->
                                      ((((cyc == 10) ##1 1'b0)[*2]) #-# 1'b1))
      multirep_reject_pass++;
  else multirep_reject_fail++;

  // A finite variable-length throughout sequence is an endpoint producer. Both paths satisfy
  // the guard, so the cycle-2 consequence passes and the cycle-3 consequence fails.
  a_throughout_mixed: assert property (@(posedge clk)
                                       (cyc == 1) |->
                                       (((cyc inside {1, 2, 3}) throughout
                                         ((cyc == 1) ##[1:2] 1'b1)) #-#
                                        (cyc == 2)))
      throughout_mixed_pass++;
  else throughout_mixed_fail++;

  // The shorter path produces one consequence, while the longer sequence thread rejects when
  // its throughout guard drops on the final sampling tick.  A rejected alternative does not
  // fail followed-by when another endpoint matches and its consequence passes.
  a_throughout_partial: assert property (@(posedge clk)
                                         (cyc == 4) |->
                                         (((cyc inside {4, 5}) throughout
                                           ((cyc == 4) ##[1:2] 1'b1)) #-#
                                          (cyc == 5)))
      throughout_partial_pass++;
  else throughout_partial_fail++;

  // #=# advances independently from each guarded endpoint.
  a_throughout_nonoverlap: assert property (@(posedge clk)
                                            (cyc == 7) |->
                                            (((cyc inside {7, 8, 9}) throughout
                                              ((cyc == 7) ##[1:2] 1'b1)) #=#
                                             (cyc inside {9, 10})))
      throughout_nonoverlap_pass++;
  else begin
    throughout_nonoverlap_fail++;
    throughout_nonoverlap_fail_cycle_sum += cyc;
  end

  property p_throughout_payload;
    int endpoint;
    @(posedge clk) (cyc == 11) |->
        (((cyc inside {11, 12, 13}) throughout
          ((cyc == 11) ##[1:2] (1'b1, endpoint = cyc))) #-#
         (endpoint == cyc));
  endproperty

  // Each endpoint carries its own match-item payload into its followed-by consequence.
  a_throughout_payload: assert property (p_throughout_payload)
      throughout_payload_pass++;
  else throughout_payload_fail++;

  // If every guarded path rejects, followed-by reports one non-vacuous antecedent failure.
  a_throughout_reject: assert property (@(posedge clk)
                                        (cyc == 14) |->
                                        ((1'b1 throughout
                                          ((cyc == 14) ##[1:2] 1'b0)) #-#
                                         1'b1))
      throughout_reject_pass++;
  else throughout_reject_fail++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 18) begin
      `checkd(overlap_pass, 1);
      `checkd(overlap_fail, 0);
      `checkd(antecedent_fail, 1);
      `checkd(nonoverlap_pass, 1);
      `checkd(nonoverlap_fail, 1);
      `checkd(range_overlap_pass, 1);
      `checkd(range_overlap_fail, 1);
      `checkd(range_nonoverlap_pass, 2);
      `checkd(range_nonoverlap_fail, 0);
      `checkd(range_antecedent_fail, 1);
      `checkd(range_payload_pass, 2);
      `checkd(range_payload_fail, 0);
      `checkd(or_overlap_pass, 2);
      // Bare followed-by starts once on every enabled clock. Attempts beginning after the
      // selected start reject non-vacuously; the bounded disable windows make those counts exact.
      `checkd(or_overlap_fail, 1);
      `checkd(or_nonoverlap_pass, 2);
      `checkd(or_nonoverlap_cycle_sum, 15);
      `checkd(or_nonoverlap_fail, 4);
      `checkd(or_exhaust_fail, 3);
      `checkd(or_nested_pass, 2);
      `checkd(or_nested_fail, 0);
      `checkd(or_payload_pass, 2);
      `checkd(or_payload_fail, 1);
      `checkd(goto_exact_pass, 1);
      `checkd(goto_exact_fail, 0);
      `checkd(goto_range_pass, 1);
      `checkd(goto_range_fail, 1);
      `checkd(goto_nonoverlap_pass, 1);
      `checkd(goto_nonoverlap_fail, 0);
      `checkd(noncons_pass, 2);
      `checkd(noncons_fail, 0);
      `checkd(cons_range_pass, 2);
      `checkd(cons_range_fail, 0);
      `checkd(cons_reject_pass, 0);
      `checkd(cons_reject_fail, 1);
      `checkd(goto_payload_pass, 1);
      `checkd(goto_payload_fail, 0);
      `checkd(bare_goto_pass, 2);
      `checkd(bare_goto_fail, 0);
      `checkd(multirep_pass, 1);
      `checkd(multirep_fail, 0);
      `checkd(multirep_next_pass, 1);
      `checkd(multirep_next_fail, 0);
      `checkd(multirep_range_pass, 1);
      `checkd(multirep_range_fail, 1);
      `checkd(multirep_reject_pass, 0);
      `checkd(multirep_reject_fail, 1);
      `checkd(throughout_mixed_pass, 1);
      `checkd(throughout_mixed_fail, 1);
      `checkd(throughout_partial_pass, 1);
      `checkd(throughout_partial_fail, 0);
      `checkd(throughout_nonoverlap_pass, 2);
      `checkd(throughout_nonoverlap_fail, 0);
      `checkd(throughout_nonoverlap_fail_cycle_sum, 0);
      `checkd(throughout_payload_pass, 2);
      `checkd(throughout_payload_fail, 0);
      `checkd(throughout_reject_pass, 0);
      `checkd(throughout_reject_fail, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
