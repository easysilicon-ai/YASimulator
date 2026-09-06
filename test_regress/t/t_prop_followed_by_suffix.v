// DESCRIPTION: Verilator: Occurrence repetition suffix as followed-by antecedent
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
  int goto_pass = 0;
  int goto_fail = 0;
  int goto_range_pass = 0;
  int goto_range_fail = 0;
  int goto_next_pass = 0;
  int goto_next_fail = 0;
  int exhaust_pass = 0;
  int exhaust_fail = 0;
  int noncons_pass = 0;
  int noncons_fail = 0;
  int payload_pass = 0;
  int payload_fail = 0;
  int nested_pass = 0;
  int nested_fail = 0;
  int nested_next_pass = 0;
  int nested_next_fail = 0;
  int nested_sequence_pass = 0;
  int nested_sequence_fail = 0;
  int cons_suffix_pass = 0;
  int cons_suffix_fail = 0;
  int cons_suffix_range_pass = 0;
  int cons_suffix_range_fail = 0;
  int cons_suffix_payload_pass = 0;
  int cons_suffix_payload_fail = 0;
  int cons_suffix_next_pass = 0;
  int cons_suffix_next_fail = 0;
  int cons_suffix_reject_pass = 0;
  int cons_suffix_reject_fail = 0;

  property p_payload;
    int captured;
    @(posedge clk)
        ((cyc == 1, captured = cyc)[->1] ##1 (cyc == 2 && captured == 1)) #-#
        (captured == 1);
  endproperty

  property p_cons_suffix_payload;
    int captured;
    @(posedge clk)
        (cyc == 0) |->
        ((((cyc inside {0, 1}), captured = cyc)[*1:2] ##1 1'b1) #-#
         (captured == cyc - 1));
  endproperty

  always #1 clk = !clk;

  initial begin
    // The goto endpoint is not the complete antecedent endpoint. The fixed suffix must first
    // match, after which #-# starts its consequence on that same assertion clock.
    a_goto: assert property (@(posedge clk)
                             ((cyc == 1)[->1] ##1 (cyc == 2)) #-# (cyc == 2))
      goto_pass++;
    else goto_fail++;

    // Both accepted goto counts start independent suffixes and publish two full antecedent
    // endpoints. Neither endpoint may be collapsed by the queue coordinator.
    a_goto_range: assert property (@(posedge clk)
                                   ((cyc inside {1, 3})[->1:2] ##1 1'b1) #-#
                                   (cyc inside {2, 4}))
      goto_range_pass++;
    else goto_range_fail++;

    // #=# advances one semantic assertion clock after the suffix endpoint.
    a_goto_next: assert property (@(posedge clk)
                                  ((cyc == 1)[->1] ##1 (cyc == 2)) #=# (cyc == 3))
      goto_next_pass++;
    else goto_next_fail++;

    // The occurrence producer has closed, but failure is delayed until its one outstanding
    // suffix token rejects. Only then is the followed-by antecedent known to have no endpoint.
    a_exhaust: assert property (@(posedge clk)
                                ((cyc == 1)[->1] ##1 1'b0) #-# 1'b1)
      exhaust_pass++;
    else exhaust_fail++;

    // [=1] retains its trailing endpoints. A second occurrence closes the exact-count producer;
    // the cycle-2 trailing endpoint is the only one whose ##1 suffix succeeds at cycle 3.
    a_noncons: assert property (@(posedge clk)
                                ((cyc inside {1, 4})[=1] ##1 (cyc == 3)) #-#
                                (cyc == 3))
      noncons_pass++;
    else noncons_fail++;

    // The suffix token and its followed-by consequence must see the property-local snapshot
    // captured by their own accepted occurrence.
    a_payload: assert property (p_payload)
      payload_pass++;
    else payload_fail++;

    // A fixed outer implication can gate the occurrence/suffix followed-by producer without
    // flattening its endpoint multiplicity.
    a_nested: assert property (@(posedge clk)
                               (cyc == 0) |->
                               (((cyc == 1)[->1] ##1 (cyc == 2)) #-# (cyc == 2)))
      nested_pass++;
    else nested_fail++;

    // The outer |=> handoff is distinct from the inner #=# handoff.
    a_nested_next: assert property (@(posedge clk)
                                    (cyc == 0) |=>
                                    (((cyc == 2)[->1] ##1 (cyc == 3)) #=# (cyc == 4)))
      nested_next_pass++;
    else nested_next_fail++;

    // The gate itself may be a fixed multi-cycle sequence; the occurrence search starts at its
    // endpoint and still cannot consume that same assertion-clock sample.
    a_nested_sequence: assert property (@(posedge clk)
                                        ((cyc == 0) ##1 (cyc == 1)) |->
                                        (((cyc == 2)[->1] ##1 (cyc == 3)) #-# (cyc == 3)))
      nested_sequence_pass++;
    else nested_sequence_fail++;

    // A finite consecutive repetition may complete before an additional fixed suffix. The
    // followed-by consequence starts only after that complete suffix endpoint.
    a_cons_suffix: assert property (@(posedge clk)
                                    (cyc == 0) |->
                                    (((cyc inside {0, 1})[*2] ##1 (cyc == 2)) #-#
                                     (cyc == 2)))
      cons_suffix_pass++;
    else cons_suffix_fail++;

    // Each legal repetition count owns a separate suffix and followed-by consequence.
    a_cons_suffix_range: assert property (@(posedge clk)
                                          (cyc == 0) |->
                                          (((cyc inside {0, 1})[*1:2] ##1 1'b1) #-#
                                           (cyc inside {1, 2})))
      cons_suffix_range_pass++;
    else cons_suffix_range_fail++;

    // Expanded repetition paths own independent property-local payload.  The one-cycle path
    // carries captured=0 to cycle 1; the two-cycle path carries captured=1 to cycle 2.
    a_cons_suffix_payload: assert property (p_cons_suffix_payload)
      cons_suffix_payload_pass++;
    else cons_suffix_payload_fail++;

    // #=# advances from the complete suffix endpoint.
    a_cons_suffix_next: assert property (@(posedge clk)
                                         (cyc == 0) |->
                                         (((cyc inside {0, 1})[*2] ##1 (cyc == 2)) #=#
                                          (cyc == 3)))
      cons_suffix_next_pass++;
    else cons_suffix_next_fail++;

    // All expanded antecedent paths reject, so followed-by publishes exactly one failure.
    a_cons_suffix_reject: assert property (@(posedge clk)
                                           (cyc == 0) |->
                                           (((cyc inside {0, 1})[*1:2] ##1 1'b0) #-# 1'b1))
      cons_suffix_reject_pass++;
    else cons_suffix_reject_fail++;
  end

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 7) begin
      `checkd(goto_pass, 1);
      `checkd(goto_fail, 0);
      `checkd(goto_range_pass, 2);
      `checkd(goto_range_fail, 0);
      `checkd(goto_next_pass, 1);
      `checkd(goto_next_fail, 0);
      `checkd(exhaust_pass, 0);
      `checkd(exhaust_fail, 1);
      `checkd(noncons_pass, 1);
      `checkd(noncons_fail, 0);
      `checkd(payload_pass, 1);
      `checkd(payload_fail, 0);
      `checkd(nested_pass, 1);
      `checkd(nested_fail, 0);
      `checkd(nested_next_pass, 1);
      `checkd(nested_next_fail, 0);
      `checkd(nested_sequence_pass, 1);
      `checkd(nested_sequence_fail, 0);
      `checkd(cons_suffix_pass, 1);
      `checkd(cons_suffix_fail, 0);
      `checkd(cons_suffix_range_pass, 2);
      `checkd(cons_suffix_range_fail, 0);
      `checkd(cons_suffix_payload_pass, 2);
      `checkd(cons_suffix_payload_fail, 0);
      `checkd(cons_suffix_next_pass, 1);
      `checkd(cons_suffix_next_fail, 0);
      `checkd(cons_suffix_reject_pass, 0);
      `checkd(cons_suffix_reject_fail, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
