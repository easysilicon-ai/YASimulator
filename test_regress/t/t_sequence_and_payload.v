// DESCRIPTION: Verilator: Finite sequence and with attempt-local payload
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
  int direct_left_calls = 0;
  int direct_right_calls = 0;
  int direct_hits = 0;
  int cover_left_calls = 0;
  int cover_right_calls = 0;
  int cover_hits = 0;
  int cross_left_calls = 0;
  int cross_right_calls = 0;
  int cross_hits = 0;
  int consequent_left_calls = 0;
  int consequent_right_calls = 0;
  int consequent_passes = 0;
  int consequent_failures = 0;
  int antecedent_left_calls = 0;
  int antecedent_right_calls = 0;
  int antecedent_results = 0;
  int antecedent_result_sum = 0;
  int antecedent_passes = 0;
  int antecedent_failures = 0;
  int losing_calls = 0;
  int losing_failures = 0;
  int overlap_passes = 0;
  int overlap_failures = 0;
  int multi_range_left_calls = 0;
  int multi_range_right_calls = 0;
  int multi_range_hits = 0;
  int nested_left_calls = 0;
  int nested_middle_calls = 0;
  int nested_right_calls = 0;
  int nested_results = 0;
  int nested_result_sum = 0;
  int nested_passes = 0;
  int nested_failures = 0;
  bit nested_disable = 0;
  int disabled_endpoint_calls = 0;
  int disabled_results = 0;
  int disabled_failures = 0;
  int migrated_left_range_hits = 0;
  int migrated_right_range_hits = 0;

  function void record_direct_left();
    direct_left_calls++;
  endfunction

  function void record_direct_right();
    direct_right_calls++;
  endfunction

  function void record_cover_left();
    cover_left_calls++;
  endfunction

  function void record_cover_right();
    cover_right_calls++;
  endfunction

  function void record_cross_left();
    cross_left_calls++;
  endfunction

  function void record_cross_right();
    cross_right_calls++;
  endfunction

  function void record_consequent_left();
    consequent_left_calls++;
  endfunction

  function void record_consequent_right();
    consequent_right_calls++;
  endfunction

  function void record_antecedent_left();
    antecedent_left_calls++;
  endfunction

  function void record_antecedent_right();
    antecedent_right_calls++;
  endfunction

  function void record_antecedent_result(input int value);
    antecedent_results++;
    antecedent_result_sum += value;
  endfunction

  function void record_losing();
    losing_calls++;
  endfunction

  function void record_multi_range_left();
    multi_range_left_calls++;
  endfunction

  function void record_multi_range_right();
    multi_range_right_calls++;
  endfunction

  function void record_nested_left();
    nested_left_calls++;
  endfunction

  function void record_nested_middle();
    nested_middle_calls++;
  endfunction

  function void record_nested_right();
    nested_right_calls++;
  endfunction

  function void record_nested_result(input int value);
    nested_results++;
    nested_result_sum += value;
  endfunction

  function void record_disabled_endpoint();
    disabled_endpoint_calls++;
  endfunction

  function void record_disabled_result();
    disabled_results++;
  endfunction

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  // Unequal operands are evaluated independently and complete at the later
  // endpoint. Each fixed operand executes its source match item once.
  cover property (@(posedge clk)
      (((cyc == 1, record_direct_left()) ##1 1'b1) and
       ((cyc == 1, record_direct_right()) ##2 1'b1))) direct_hits++;

  // The left ranged operand owns two endpoint threads. The fixed right operand
  // is evaluated once and is paired with both left endpoints by the coordinator.
  cover sequence (@(posedge clk)
      (((cyc == 3, record_cover_left()) ##[1:2] 1'b1) and
       ((cyc == 3, record_cover_right()) ##1 1'b1))) cover_hits++;

  // Two endpoints from each independently evaluated operand form four endpoint
  // pairs. Match items execute twice per operand, not once per Cartesian pair.
  cover sequence (@(posedge clk)
      (((cyc == 3, record_cross_left()) ##[1:2] 1'b1) and
       ((cyc == 3, record_cross_right()) ##[1:2] 1'b1))) cross_hits++;

  // Both legal endpoint pairs finish on cycle 7. A property consequent resolves
  // once even though the ranged operand published two endpoint tokens.
  assert property (@(posedge clk)
      (cyc == 5) |->
      (((1'b1, record_consequent_left()) ##[1:2] 1'b1) and
       ((1'b1, record_consequent_right()) ##2 1'b1)))
    consequent_passes++;
  else consequent_failures++;

  // As an antecedent, both combined endpoints start consequences. The value
  // written only by the left operand flows out independently from each endpoint.
  property p_antecedent;
    int saved;
    @(posedge clk)
        (((cyc == 8) ##[1:2]
              (1'b1, saved = cyc, record_antecedent_left())) and
         ((cyc == 8, record_antecedent_right()) ##1 1'b1)) |->
            ##1 (1'b1, record_antecedent_result(saved));
  endproperty

  assert property (p_antecedent)
    antecedent_passes++;
  else antecedent_failures++;

  // A successful shorter operand executes its match item even when the longer
  // peer later rejects the composite sequence.
  assert property (@(posedge clk)
      (cyc == 12) |->
      (((1'b1, record_losing()) ##1 1'b1) and
       (1'b1 ##2 1'b0)))
  else losing_failures++;

  // Two starts one clock apart must retain independent automatic payload.
  property p_overlap;
    int saved;
    @(posedge clk)
        (cyc inside {15, 16}) |->
        (((1'b1, saved = cyc) ##1 (cyc == saved + 1)) and
         (1'b1 ##2 1'b1));
  endproperty

  assert property (p_overlap)
    overlap_passes++;
  else overlap_failures++;

  // Two ranged concatenation sites create four distinct left paths, including
  // two paths at the same endpoint. The right operand creates three paths.
  // Sequence-and publishes all twelve endpoint pairs without multiplying the
  // source match items by the Cartesian pairing step.
  cover sequence (@(posedge clk)
      ((((cyc == 20, record_multi_range_left()) ##[1:2] 1'b1) ##[1:2] 1'b1) and
       ((cyc == 20, record_multi_range_right()) ##[2:4] 1'b1))) multi_range_hits++;

  // A recursively nested intersect publishes the two equal endpoints into the
  // enclosing and. The local written by the left intersect operand must retain
  // the value belonging to each endpoint when its consequent starts.
  property p_nested_intersect_and;
    int saved;
    @(posedge clk)
        ((((cyc == 25) ##[1:2]
               (1'b1, saved = cyc, record_nested_left())) intersect
          ((cyc == 25, record_nested_middle()) ##[1:2] 1'b1)) and
         ((cyc == 25, record_nested_right()) ##1 1'b1)) |->
            ##1 (1'b1, record_nested_result(saved));
  endproperty

  assert property (p_nested_intersect_and)
    nested_passes++;
  else nested_failures++;

  // The first start is canceled between its prefix and candidate endpoints.
  // The second start proves the recursive producer recovers with two endpoints.
  property p_nested_disable;
    @(posedge clk) disable iff (nested_disable)
        ((((cyc inside {29, 31}) ##[1:2]
               (1'b1, record_disabled_endpoint())) intersect
          ((cyc inside {29, 31}) ##[1:2] 1'b1)) and
         ((cyc inside {29, 31}) ##1 1'b1)) |->
            (1'b1, record_disabled_result());
  endproperty

  assert property (p_nested_disable)
  else disabled_failures++;

  // These direct property forms used to be rejected when the ranged operand
  // appeared on either side of sequence `and`.  A property consumes the first
  // combined endpoint, unlike `cover sequence`, which publishes both.
  cover property (@(posedge clk)
      (((cyc == 33) ##[1:2] 1'b1) and (cyc == 33))) migrated_left_range_hits++;
  cover property (@(posedge clk)
      ((cyc == 33) and ((cyc == 33) ##[1:2] 1'b1))) migrated_right_range_hits++;

  initial $assertvacuousoff;

  always @(negedge clk) begin
    if (cyc == 30) nested_disable = 1;
    if (cyc == 31) nested_disable = 0;
    if (cyc == 36) begin
      `checkd(direct_left_calls, 1);
      `checkd(direct_right_calls, 1);
      `checkd(direct_hits, 1);
      `checkd(cover_left_calls, 2);
      `checkd(cover_right_calls, 1);
      `checkd(cover_hits, 2);
      `checkd(cross_left_calls, 2);
      `checkd(cross_right_calls, 2);
      `checkd(cross_hits, 4);
      `checkd(consequent_left_calls, 2);
      `checkd(consequent_right_calls, 1);
      `checkd(consequent_passes, 1);
      `checkd(consequent_failures, 0);
      `checkd(antecedent_left_calls, 2);
      `checkd(antecedent_right_calls, 1);
      `checkd(antecedent_results, 2);
      `checkd(antecedent_result_sum, 19);
      `checkd(antecedent_passes, 2);
      `checkd(antecedent_failures, 0);
      `checkd(losing_calls, 1);
      `checkd(losing_failures, 1);
      `checkd(overlap_passes, 2);
      `checkd(overlap_failures, 0);
      `checkd(multi_range_left_calls, 4);
      `checkd(multi_range_right_calls, 3);
      `checkd(multi_range_hits, 12);
      `checkd(nested_left_calls, 2);
      `checkd(nested_middle_calls, 2);
      `checkd(nested_right_calls, 1);
      `checkd(nested_results, 2);
      `checkd(nested_result_sum, 53);
      `checkd(nested_passes, 2);
      `checkd(nested_failures, 0);
      `checkd(disabled_endpoint_calls, 2);
      `checkd(disabled_results, 2);
      `checkd(disabled_failures, 0);
      `checkd(migrated_left_range_hits, 1);
      `checkd(migrated_right_range_hits, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
