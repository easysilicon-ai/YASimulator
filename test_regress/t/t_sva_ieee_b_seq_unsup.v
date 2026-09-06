// DESCRIPTION: Verilator: IEEE 1800 first_match sequence match item tests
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
  int item_calls = 0;
  int overlap_calls = 0;
  int overlap_sum = 0;
  int endpoint_calls = 0;
  int disabled_calls = 0;
  int disabled_value = 0;
  int nested_item_calls = 0;
  int nested_item_log = 0;
  int nested_item_sum = 0;
  int unbounded_item_calls = 0;
  int unbounded_item_log = 0;
  int unbounded_item_sum = 0;
  int deep_item_calls = 0;
  int deep_item_log = 0;
  int deep_item_sum = 0;
  int branch_item_calls = 0;
  int branch_item_log = 0;
  int branch_payload_calls = 0;
  int branch_payload_value = 0;
  int branch_tie_calls = 0;
  int branch_tie_sum = 0;
  int branch_tie_consequent_calls = 0;
  int branch_tie_consequent_sum = 0;
  int branch_tie_start_calls = 0;
  int branch_tie_start_sum = 0;
  int parallel_and_seed = 0;
  int parallel_and_calls = 0;
  int parallel_and_sum = 0;
  int parallel_intersect_seed = 0;
  int parallel_intersect_calls = 0;
  int parallel_intersect_sum = 0;
  int parallel_within_calls = 0;
  int parallel_within_sum = 0;
  int parallel_consequent_start_calls = 0;
  int parallel_consequent_start_sum = 0;
  int parallel_consequent_calls = 0;
  int parallel_consequent_sum = 0;
  int hits = 0;
  int overlap_hits = 0;
  int disabled_hits = 0;
  int nested_item_hits = 0;
  int unbounded_item_hits = 0;
  int deep_item_hits = 0;
  int branch_item_hits = 0;
  int branch_consequent_hits = 0;
  int branch_antecedent_hits = 0;
  int branch_payload_hits = 0;
  int branch_tie_hits = 0;
  int branch_tie_consequent_hits = 0;
  int parallel_and_hits = 0;
  int parallel_intersect_hits = 0;
  int parallel_within_hits = 0;
  int parallel_consequent_hits = 0;
  bit disabled = 0;

  always #1 clk = !clk;

  function void record_item(int value);
    item_calls++;
    `checkd(value, 2);
  endfunction

  function bit endpoint_item(int value);
    endpoint_calls++;
    return cyc == value;
  endfunction

  function void record_overlap(int value);
    overlap_calls++;
    overlap_sum += value;
  endfunction

  function void record_disabled(int value);
    disabled_calls++;
    disabled_value = value;
  endfunction

  function void record_nested_item(int tag, int value);
    nested_item_calls++;
    nested_item_log = 10 * nested_item_log + tag;
    nested_item_sum += value;
  endfunction

  function void record_unbounded_item(int tag, int value);
    unbounded_item_calls++;
    unbounded_item_log = 10 * unbounded_item_log + tag;
    unbounded_item_sum += value;
  endfunction

  function void record_deep_item(int tag, int value);
    deep_item_calls++;
    deep_item_log = 10 * deep_item_log + tag;
    deep_item_sum += value;
  endfunction

  function void record_branch_item(int tag);
    branch_item_calls++;
    branch_item_log = 10 * branch_item_log + tag;
  endfunction

  function void record_branch_payload(int value);
    branch_payload_calls++;
    branch_payload_value = value;
  endfunction

  function void record_branch_tie(int value);
    branch_tie_calls++;
    branch_tie_sum += value;
  endfunction

  function void record_branch_tie_start(int value);
    branch_tie_start_calls++;
    branch_tie_start_sum += value;
  endfunction

  function bit record_branch_tie_consequent(int value);
    branch_tie_consequent_calls++;
    branch_tie_consequent_sum += value;
    return cyc == 15;
  endfunction

  function int next_parallel_and_payload();
    parallel_and_seed++;
    return parallel_and_seed == 1 ? 31 : 47;
  endfunction

  function void record_parallel_and(int value);
    parallel_and_calls++;
    parallel_and_sum += value;
  endfunction

  function int next_parallel_intersect_payload();
    parallel_intersect_seed++;
    return parallel_intersect_seed == 1 ? 11 : 17;
  endfunction

  function void record_parallel_intersect(int value);
    parallel_intersect_calls++;
    parallel_intersect_sum += value;
  endfunction

  function void record_parallel_within(int value);
    parallel_within_calls++;
    parallel_within_sum += value;
  endfunction

  function void record_parallel_consequent_start(int value);
    parallel_consequent_start_calls++;
    parallel_consequent_start_sum += value;
  endfunction

  function bit record_parallel_consequent(int value);
    parallel_consequent_calls++;
    parallel_consequent_sum += value;
    return cyc == 31;
  endfunction

  // SVA-084: Select the first of two possible endpoints, then execute match items in order.
  /* verilator lint_off SIDEEFFECT */
  sequence seq_sva084;
    int payload;
    first_match((cyc == 1) ##[1:2] endpoint_item(2),
                payload = cyc, record_item(payload));
  endsequence
  /* verilator lint_on SIDEEFFECT */
  cover property (@(posedge clk) seq_sva084) hits++;

  // Two overlapping starts ending on the same tick retain two independent matches.
  sequence seq_sva084_overlap;
    first_match((cyc inside {[1 : 2]}) ##[1:2] (cyc == 3), record_overlap(cyc));
  endsequence
  cover sequence (@(posedge clk) seq_sva084_overlap) overlap_hits++;

  // A disable pulse between candidates cancels that attempt without leaving a zombie process.
  property prop_sva084_disabled;
    int payload;
    disable iff (disabled)
      first_match((cyc inside {8, 12}) ##[1:3] (cyc inside {11, 13}),
                  payload = cyc, record_disabled(payload));
  endproperty
  cover property (@(posedge clk) prop_sva084_disabled) disabled_hits++;

  // A match item on the prefix captures the attempt-local payload.  The earliest successful
  // endpoint consumes it before the outer first_match item runs; the false lower-bound
  // candidate executes no side effects.
  sequence seq_sva084_nested_item;
    int payload;
    first_match(((cyc == 4, payload = cyc, record_nested_item(1, payload))
                 ##1 (cyc == 5, record_nested_item(2, payload)))
                 ##[1:2] (cyc == 7, record_nested_item(3, payload)),
                record_nested_item(4, payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_nested_item) nested_item_hits++;

  sequence seq_sva084_unbounded_item;
    int payload;
    first_match(((cyc == 7, payload = cyc) ##[1:$]
                 (cyc == 10, record_unbounded_item(1, payload))),
                record_unbounded_item(2, payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_unbounded_item) unbounded_item_hits++;

  // A fixed linear operand may contain match items at any concatenation depth.  Every item
  // executes at its own successful endpoint before the item attached to first_match.
  sequence seq_sva084_deep_item;
    int payload;
    first_match(((((cyc == 1, payload = cyc, record_deep_item(1, payload))
                   ##0 (cyc == 1, record_deep_item(2, payload)))
                  ##1 (cyc == 2, record_deep_item(3, payload)))
                 ##1 (cyc == 3, record_deep_item(4, payload))),
                record_deep_item(5, payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_deep_item) deep_item_hits++;

  // A sequence-or starts both fixed-linear branches.  first_match selects the branch with the
  // earliest endpoint, executes that endpoint's item, then executes its own item.  The later
  // branch must be cancelled before its endpoint side effect can run.
  sequence seq_sva084_branch_item;
    first_match((((cyc == 1) ##2 (cyc == 3, record_branch_item(1))) or
                 ((cyc == 1) ##1 (cyc == 2, record_branch_item(2)))),
                record_branch_item(3));
  endsequence
  cover property (@(posedge clk) seq_sva084_branch_item) branch_item_hits++;

  cover property (@(posedge clk)
                  (cyc == 4) |->
                  first_match((((cyc == 4) ##2 (cyc == 6, record_branch_item(4))) or
                               ((cyc == 4) ##1 (cyc == 5, record_branch_item(5)))),
                              record_branch_item(6))) branch_consequent_hits++;

  cover property (@(posedge clk)
                  first_match((((cyc == 7) ##2 (cyc == 9, record_branch_item(7))) or
                               ((cyc == 7) ##1 (cyc == 8, record_branch_item(8)))),
                              record_branch_item(9)) |->
                  (cyc == 8)) branch_antecedent_hits++;

  // Each branch owns a distinct copy of the sequence local.  Only the earliest branch's copy
  // may flow to the item attached to first_match.
  sequence seq_sva084_branch_payload;
    int payload;
    first_match((((cyc == 10, payload = 10) ##2 (cyc == 12)) or
                 ((cyc == 10, payload = 20) ##1 (cyc == 11))),
                record_branch_payload(payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_branch_payload) branch_payload_hits++;

  // IEEE 1800-2023 16.9.8 retains every match whose endpoint is tied for earliest.  Each tied
  // branch therefore flows its own local-variable valuation through the outer match item and
  // produces a distinct cover match.
  sequence seq_sva084_branch_tie;
    int payload;
    first_match((((cyc == 13, payload = 31) ##1 (cyc == 14)) or
                 ((cyc == 13, payload = 47) ##1 (cyc == 14))),
                record_branch_tie(payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_branch_tie) branch_tie_hits++;

  // The tied endpoints also remain distinct when first_match is an implication antecedent.
  // Each continuation waits one more clock and must retain the valuation from its own branch.
  property prop_sva084_branch_tie_consequent;
    int payload;
    first_match((((cyc == 13, payload = 31) ##1 (cyc == 14)) or
                 ((cyc == 13, payload = 47) ##1 (cyc == 14))),
                record_branch_tie_start(payload))
      |=> record_branch_tie_consequent(payload);
  endproperty
  cover property (@(posedge clk) prop_sva084_branch_tie_consequent)
      branch_tie_consequent_hits++;

  // A finite sequence-and has two distinct endpoint products tied at the earliest completion:
  // the left ##1 path waits for the right ##2 path, while the left ##2 path completes with it.
  // first_match retains both products and each product carries its private payload valuation.
  sequence seq_sva084_parallel_and;
    int payload;
    first_match(((((cyc == 19, payload = next_parallel_and_payload())
                   ##[1:2] (cyc inside {20, 21})) and
                  ((cyc == 19) ##2 (cyc == 21)))),
                record_parallel_and(payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_parallel_and) parallel_and_hits++;

  // The two middle-delay realizations (1+1 and 2+0) give intersect two equal-window matches at
  // cyc 24. The earlier realization rejects, and the otherwise-matching later realization is
  // discarded before its endpoint item can execute.
  sequence seq_sva084_parallel_intersect;
    int payload;
    first_match(((((cyc == 22) ##[1:2] 1'b1 ##[0:1]
                   (cyc inside {24, 25}, payload = next_parallel_intersect_payload())) intersect
                  ((cyc == 22) ##2 (cyc == 24)))),
                record_parallel_intersect(payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_parallel_intersect) parallel_intersect_hits++;

  // A zero-length inner sequence has three legal placements within the two-cycle outer
  // sequence. All placements end with the outer sequence and therefore all three are retained.
  sequence seq_sva084_parallel_within;
    int payload;
    first_match((((1'b1, payload = cyc) within
                  ((cyc == 25) ##2 (cyc == 27)))),
                record_parallel_within(payload));
  endsequence
  cover property (@(posedge clk) seq_sva084_parallel_within) parallel_within_hits++;

  // Tied parallel endpoints remain separate when they start a delayed implication consequence.
  property prop_sva084_parallel_consequent;
    int payload;
    first_match((((1'b1, payload = cyc) within
                  ((cyc == 28) ##2 (cyc == 30)))),
                record_parallel_consequent_start(payload))
      |=> record_parallel_consequent(payload);
  endproperty
  cover property (@(posedge clk) prop_sva084_parallel_consequent)
      parallel_consequent_hits++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 9) disabled = 1;
    if (cyc == 10) disabled = 0;
    if (cyc == 33) begin
      `checkd(hits, 1);
      `checkd(item_calls, 1);
      `checkd(endpoint_calls, 1);
      `checkd(overlap_hits, 2);
      `checkd(overlap_calls, 2);
      `checkd(overlap_sum, 6);
      `checkd(disabled_hits, 1);
      `checkd(disabled_calls, 1);
      `checkd(disabled_value, 13);
      `checkd(nested_item_hits, 1);
      `checkd(nested_item_calls, 4);
      `checkd(nested_item_log, 1234);
      `checkd(nested_item_sum, 16);
      `checkd(unbounded_item_hits, 1);
      `checkd(unbounded_item_calls, 2);
      `checkd(unbounded_item_log, 12);
      `checkd(unbounded_item_sum, 14);
      `checkd(deep_item_hits, 1);
      `checkd(deep_item_calls, 5);
      `checkd(deep_item_log, 12345);
      `checkd(deep_item_sum, 5);
      `checkd(branch_item_hits, 1);
      `checkd(branch_consequent_hits, 1);
      `checkd(branch_antecedent_hits, 1);
      `checkd(branch_item_calls, 6);
      `checkd(branch_item_log, 235689);
      `checkd(branch_payload_hits, 1);
      `checkd(branch_payload_calls, 1);
      `checkd(branch_payload_value, 20);
      `checkd(branch_tie_hits, 2);
      `checkd(branch_tie_calls, 2);
      `checkd(branch_tie_sum, 78);
      `checkd(branch_tie_consequent_hits, 2);
      `checkd(branch_tie_start_calls, 2);
      `checkd(branch_tie_start_sum, 78);
      `checkd(branch_tie_consequent_calls, 2);
      `checkd(branch_tie_consequent_sum, 78);
      `checkd(parallel_and_hits, 2);
      `checkd(parallel_and_seed, 2);
      `checkd(parallel_and_calls, 2);
      `checkd(parallel_and_sum, 78);
      `checkd(parallel_intersect_hits, 2);
      `checkd(parallel_intersect_seed, 2);
      `checkd(parallel_intersect_calls, 2);
      `checkd(parallel_intersect_sum, 28);
      `checkd(parallel_within_hits, 3);
      `checkd(parallel_within_calls, 3);
      `checkd(parallel_within_sum, 78);
      `checkd(parallel_consequent_hits, 3);
      `checkd(parallel_consequent_start_calls, 3);
      `checkd(parallel_consequent_start_sum, 87);
      `checkd(parallel_consequent_calls, 3);
      `checkd(parallel_consequent_sum, 87);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
