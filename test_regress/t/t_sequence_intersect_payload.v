// DESCRIPTION: Verilator: Finite sequence intersect with attempt-local payload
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
  int direct_left_sum = 0;
  int direct_right_sum = 0;
  int direct_hits = 0;
  int cover_sequence_source_calls = 0;
  int cover_sequence_source_sum = 0;
  int cover_sequence_hits = 0;
  int consequent_source_calls = 0;
  int consequent_source_sum = 0;
  int consequent_passes = 0;
  int consequent_failures = 0;
  int antecedent_source_calls = 0;
  int antecedent_result_calls = 0;
  int antecedent_result_sum = 0;
  int antecedent_passes = 0;
  int antecedent_failures = 0;
  int fixed_calls = 0;
  int fixed_hits = 0;
  int losing_calls = 0;
  int losing_failures = 0;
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
  int disjoint_calls = 0;
  int disjoint_failures = 0;
  int migrated_two_ranges_hits = 0;
  int migrated_suffix_hits = 0;
  int migrated_nested_range_hits = 0;

  function void record_direct_left(input int value);
    direct_left_calls++;
    direct_left_sum += value;
  endfunction

  function void record_direct_right(input int value);
    direct_right_calls++;
    direct_right_sum += value;
  endfunction

  function void record_cover_sequence(input int value);
    cover_sequence_source_calls++;
    cover_sequence_source_sum += value;
  endfunction

  function void record_consequent_source(input int value);
    consequent_source_calls++;
    consequent_source_sum += value;
  endfunction

  function void record_antecedent_source();
    antecedent_source_calls++;
  endfunction

  function void record_antecedent_result(input int value);
    antecedent_result_calls++;
    antecedent_result_sum += value;
  endfunction

  function void record_fixed();
    fixed_calls++;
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

  function void record_disjoint();
    disjoint_calls++;
  endfunction

  always #1 clk = !clk;

  // The operands share only length two. Each finite range starts one evaluation
  // thread per linear realization, so the source match item runs twice even
  // though only the length-two realization of each operand reaches its final
  // endpoint. Their locals are independent and the value assigned by one
  // operand is never visible in its sibling.
  property p_direct;
    int left_saved;
    int right_saved;
    @(posedge clk)
        (((cyc == 1, left_saved = cyc, record_direct_left(left_saved)) ##[1:2]
              (cyc == left_saved + 2)) intersect
         ((cyc == 1, right_saved = cyc + 10, record_direct_right(right_saved)) ##[2:3]
              (cyc == right_saved - 8)));
  endproperty

  cover property (p_direct) direct_hits++;

  // A cover sequence publishes both common lengths. Each linear evaluation
  // thread also executes its own source match item.
  cover sequence (@(posedge clk)
      (((cyc == 2, record_cover_sequence(cyc)) ##[1:2] 1'b1) intersect
       ((cyc == 2) ##[1:2] 1'b1))) cover_sequence_hits++;

  // Two legal common lengths create two evaluation threads. The property
  // consequent consumes its earliest success, but both source match items have
  // already executed in their branch-private frames.
  property p_consequent;
    int saved;
    @(posedge clk)
        (cyc == 5) |->
        (((1'b1, saved = cyc, record_consequent_source(saved)) ##[1:2] 1'b1) intersect
         (1'b1 ##[1:2] 1'b1));
  endproperty

  assert property (p_consequent)
    consequent_passes++;
  else consequent_failures++;

  // As an antecedent, both common endpoints start an independent consequent
  // carrying the local value written by the left operand.
  property p_antecedent;
    int saved;
    @(posedge clk)
        (((cyc == 9, saved = cyc, record_antecedent_source()) ##[1:2] 1'b1) intersect
         ((cyc == 9) ##[1:2] 1'b1)) |->
            ##1 ((cyc inside {11, 12}), record_antecedent_result(saved));
  endproperty

  assert property (p_antecedent)
    antecedent_passes++;
  else antecedent_failures++;

  // Fixed-length payload must use the same process path; it is not safe to
  // lower match-item side effects into the static NFA merely because the
  // endpoint length is known.
  property p_fixed;
    int saved;
    @(posedge clk)
        (((cyc == 14, saved = cyc, record_fixed()) ##1 (cyc == saved + 1)) intersect
         ((cyc == 14) ##1 (cyc == 15)));
  endproperty

  cover property (p_fixed) fixed_hits++;

  // A successful operand executes its match item even when its peer later
  // rejects the composite sequence.
  assert property (@(posedge clk)
      (cyc == 17) |->
      (((1'b1, record_losing()) ##1 1'b1) intersect
       (1'b1 ##1 1'b0)))
  else losing_failures++;

  // The left operand has endpoint multiplicities 1,2,1 at offsets 2,3,4;
  // the right operand has one path at each offset. Intersect publishes only
  // the four equal-endpoint pairs, while every source path still evaluates.
  cover sequence (@(posedge clk)
      ((((cyc == 21, record_multi_range_left()) ##[1:2] 1'b1) ##[1:2] 1'b1)
       intersect ((cyc == 21, record_multi_range_right()) ##[2:4] 1'b1)))
    multi_range_hits++;

  // The nested and produces one endpoint at offset one and three endpoints at
  // offset two. Intersect retains all four equal-endpoint pairs. Each endpoint
  // must carry the local written by its own left leaf into the consequent.
  property p_nested_and_intersect;
    int saved;
    @(posedge clk)
        ((((cyc == 25) ##[1:2]
               (1'b1, saved = cyc, record_nested_left())) and
          ((cyc == 25, record_nested_middle()) ##[1:2] 1'b1)) intersect
         ((cyc == 25, record_nested_right()) ##[1:2] 1'b1)) |->
            ##1 (1'b1, record_nested_result(saved));
  endproperty

  assert property (p_nested_and_intersect)
    nested_passes++;
  else nested_failures++;

  // Disjoint fixed endpoints produce no composite endpoint. Source match items
  // still execute in their own threads and the property fails after exhaustion.
  assert property (@(posedge clk)
      (cyc == 29) |->
      (((1'b1, record_disjoint()) ##1 1'b1) intersect
       (1'b1 ##3 1'b1)))
  else disjoint_failures++;

  // Former unsupported shapes now use the same finite endpoint producer.  The
  // first pair has only length two in common.  The other two pairs have common
  // lengths {2,3,4} and {3,4,5}, respectively.
  cover sequence (@(posedge clk)
      (((cyc == 31) ##[1:3] 1'b1 ##[1:2] 1'b1) intersect
       ((cyc == 31) ##2 1'b1))) migrated_two_ranges_hits++;
  cover sequence (@(posedge clk)
      (((cyc == 33) ##[1:3] (1'b1 ##1 1'b1)) intersect
       ((cyc == 33) ##[2:4] 1'b1))) migrated_suffix_hits++;
  cover sequence (@(posedge clk)
      (((cyc == 35) ##2 (1'b1 ##[1:3] 1'b1)) intersect
       ((cyc == 35) ##[3:5] 1'b1))) migrated_nested_range_hits++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 44) begin
      `checkd(direct_left_calls, 2);
      `checkd(direct_right_calls, 2);
      `checkd(direct_left_sum, 2);
      `checkd(direct_right_sum, 22);
      `checkd(direct_hits, 1);
      `checkd(cover_sequence_source_calls, 2);
      `checkd(cover_sequence_source_sum, 4);
      `checkd(cover_sequence_hits, 2);
      `checkd(consequent_source_calls, 2);
      `checkd(consequent_source_sum, 10);
      `checkd(consequent_passes, 1);
      `checkd(consequent_failures, 0);
      `checkd(antecedent_source_calls, 2);
      `checkd(antecedent_result_calls, 2);
      `checkd(antecedent_result_sum, 18);
      `checkd(antecedent_passes, 2);
      `checkd(antecedent_failures, 0);
      `checkd(fixed_calls, 1);
      `checkd(fixed_hits, 1);
      `checkd(losing_calls, 1);
      `checkd(losing_failures, 1);
      `checkd(multi_range_left_calls, 4);
      `checkd(multi_range_right_calls, 3);
      `checkd(multi_range_hits, 4);
      `checkd(nested_left_calls, 2);
      `checkd(nested_middle_calls, 2);
      `checkd(nested_right_calls, 2);
      `checkd(nested_results, 4);
      `checkd(nested_result_sum, 106);
      `checkd(nested_passes, 4);
      `checkd(nested_failures, 0);
      `checkd(disjoint_calls, 1);
      `checkd(disjoint_failures, 1);
      `checkd(migrated_two_ranges_hits, 1);
      `checkd(migrated_suffix_hits, 3);
      `checkd(migrated_nested_range_hits, 3);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
