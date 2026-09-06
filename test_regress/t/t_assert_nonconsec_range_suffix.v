// DESCRIPTION: Verilator: SVA nonconsecutive range endpoint suffix coordinator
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
  wire occurrence = cyc == 1 || cyc == 3 || cyc == 5;
  wire overlap_occurrence = cyc == 2 || cyc == 4 || cyc == 6;

  int late_passes = 0;
  int late_failures = 0;
  int late_time = 0;
  int late_occurrence_calls = 0;
  int late_occurrence_sum = 0;
  int late_suffix_calls = 0;
  int late_suffix_sum = 0;

  int exhausted_passes = 0;
  int exhausted_failures = 0;
  int exhausted_time = 0;
  int exhausted_occurrence_calls = 0;
  int exhausted_occurrence_sum = 0;
  int exhausted_suffix_calls = 0;

  int overlap_passes = 0;
  int overlap_failures = 0;
  int overlap_time = 0;
  int overlap_occurrence_calls = 0;
  int overlap_occurrence_sum = 0;

  int next_passes = 0;
  int next_failures = 0;
  int next_time = 0;
  int next_occurrence_calls = 0;
  int next_occurrence_sum = 0;
  int next_suffix_calls = 0;

  int unbounded_passes = 0;
  int unbounded_failures = 0;
  int unbounded_time = 0;

  int cover_hits = 0;
  int cover_occurrence_calls = 0;
  int cover_occurrence_sum = 0;
  int cover_suffix_calls = 0;
  int cover_suffix_sum = 0;

  int ranged_passes = 0;
  int ranged_failures = 0;
  int ranged_time = 0;
  int ranged_suffix_calls = 0;
  int ranged_suffix_sum = 0;

  int ranged_cover_hits = 0;
  int ranged_cover_occurrence_calls = 0;
  int ranged_cover_suffix_calls = 0;
  int ranged_cover_suffix_sum = 0;

  int ranged_zero_passes = 0;
  int ranged_zero_failures = 0;
  int ranged_zero_time = 0;

  int ranged_exhausted_passes = 0;
  int ranged_exhausted_failures = 0;
  int ranged_exhausted_time = 0;
  int ranged_exhausted_suffix_calls = 0;

  int suffix_or_passes = 0;
  int suffix_or_failures = 0;
  int suffix_or_time = 0;
  int suffix_or_calls = 0;

  int suffix_or_cover_hits = 0;
  int suffix_or_cover_calls = 0;
  int suffix_or_cover_sum = 0;

  int disabled_passes = 0;
  int disabled_failures = 0;
  int disabled_occurrence_calls = 0;
  int disabled_suffix_calls = 0;
  bit rst = 0;

  function automatic void record_late_occurrence(input int value);
    late_occurrence_calls++;
    late_occurrence_sum += value;
  endfunction

  function automatic void record_late_suffix(input int value);
    late_suffix_calls++;
    late_suffix_sum += value;
  endfunction

  function automatic void record_exhausted_occurrence(input int value);
    exhausted_occurrence_calls++;
    exhausted_occurrence_sum += value;
  endfunction

  function automatic void record_exhausted_suffix(input int value);
    exhausted_suffix_calls++;
  endfunction

  function automatic void record_overlap_occurrence(input int value);
    overlap_occurrence_calls++;
    overlap_occurrence_sum += value;
  endfunction

  function automatic void record_next_occurrence(input int value);
    next_occurrence_calls++;
    next_occurrence_sum += value;
  endfunction

  function automatic void record_next_suffix(input int value);
    next_suffix_calls++;
  endfunction

  function automatic void record_disabled_occurrence(input int value);
    disabled_occurrence_calls += value;
  endfunction

  function automatic void record_disabled_suffix(input int value);
    disabled_suffix_calls += value;
  endfunction

  function automatic void record_cover_occurrence(input int value);
    cover_occurrence_calls++;
    cover_occurrence_sum += value;
  endfunction

  function automatic void record_cover_suffix(input int value);
    cover_suffix_calls++;
    cover_suffix_sum += value;
  endfunction

  function automatic void record_ranged_suffix(input int value);
    ranged_suffix_calls++;
    ranged_suffix_sum += value;
  endfunction

  function automatic void record_ranged_cover_occurrence(input int value);
    ranged_cover_occurrence_calls += value;
  endfunction

  function automatic void record_ranged_cover_suffix(input int value);
    ranged_cover_suffix_calls++;
    ranged_cover_suffix_sum += value;
  endfunction

  function automatic void record_ranged_exhausted_suffix(input int value);
    ranged_exhausted_suffix_calls += value;
  endfunction

  function automatic void record_suffix_or(input int value);
    suffix_or_calls += value;
  endfunction

  function automatic void record_suffix_or_cover(input int value);
    suffix_or_cover_calls++;
    suffix_or_cover_sum += value;
  endfunction

  property p_late_endpoint_success;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc, record_late_occurrence(payload))[=1:2]
            ##1 (cyc == payload + 2, record_late_suffix(payload));
  endproperty

  // The first suffix token fails at cycle 2. A trailing endpoint captured at cycle 2 succeeds
  // at cycle 3 with payload 1, even though the producer captures occurrence payload 3 first.
  a_late_endpoint_success: assert property (p_late_endpoint_success) begin
    late_passes++;
    late_time += $sampled(cyc);
  end else late_failures++;

  property p_complete_exhaustion;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc, record_exhausted_occurrence(payload))[=1:2]
            ##1 (1'b0, record_exhausted_suffix(payload));
  endproperty

  // Four legal endpoints reject. The occurrence at cycle 5 closes the upper trailing window;
  // it is not an accepted repetition operand and therefore must not execute its match items.
  a_complete_exhaustion: assert property (p_complete_exhaustion)
    exhausted_passes++;
  else begin
    exhausted_failures++;
    exhausted_time += $sampled(cyc);
  end

  property p_overlapping_attempts;
    int origin;
    int payload;
    @(posedge clk) ((cyc == 0 || cyc == 1), origin = cyc)
        |-> (overlap_occurrence, payload = cyc,
             record_overlap_occurrence(payload))[=1:2]
            ##1 (cyc == origin + 3 && payload == 2);
  endproperty

  // Adjacent attempts resolve at cycles 3 and 4. At cycle 4 the second producer writes payload
  // 4 before an older endpoint token checks its private payload 2.
  a_overlapping_attempts: assert property (p_overlapping_attempts) begin
    overlap_passes++;
    overlap_time += $sampled(cyc);
  end else overlap_failures++;

  property p_nonoverlapped_zero_suffix;
    int payload;
    @(posedge clk) (cyc == 0)
        |=> ((cyc == 1 || cyc == 2), payload = cyc,
             record_next_occurrence(payload))[=1:2]
            ##0 (payload == 2, record_next_suffix(payload));
  endproperty

  // |=> starts its consequent at cycle 1, and occurrence search starts one clock later. Thus the
  // true sample at cycle 1 is ignored and the ##0 suffix resolves from cycle 2.
  a_nonoverlapped_zero_suffix: assert property (p_nonoverlapped_zero_suffix) begin
    next_passes++;
    next_time += $sampled(cyc);
  end else next_failures++;

  property p_unbounded_upper;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (cyc == 1, payload = cyc)[=1:$] ##1 (cyc == 4 && payload == 1);
  endproperty

  // The unbounded producer retains trailing endpoints until the cycle-3 endpoint succeeds at 4.
  a_unbounded_upper: assert property (p_unbounded_upper) begin
    unbounded_passes++;
    unbounded_time += $sampled(cyc);
  end else unbounded_failures++;

  property p_cover_all_endpoints;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc, record_cover_occurrence(payload))[=1:2]
            ##1 (cyc == payload + 1, record_cover_suffix(payload));
  endproperty

  // A cover property publishes both successful suffix endpoints from the same attempt instead
  // of applying the assertion property's first-success policy.
  c_cover_all_endpoints: cover property (p_cover_all_endpoints) cover_hits++;

  property p_ranged_suffix_first_success;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc)[=1:1]
            ##[1:2] (cyc == payload + 2, record_ranged_suffix(payload));
  endproperty

  // The endpoint at cycle 1 starts offsets 1 and 2, while its trailing endpoint at cycle 2
  // starts another pair. Two tokens succeed together at cycle 3, but an assertion property
  // resolves once and executes one successful endpoint's match items.
  a_ranged_suffix_first_success: assert property (p_ranged_suffix_first_success) begin
    ranged_passes++;
    ranged_time += $sampled(cyc);
  end else ranged_failures++;

  property p_ranged_suffix_cover;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc,
             record_ranged_cover_occurrence(payload))[=1:1]
            ##[1:2] (payload == 1, record_ranged_cover_suffix(payload));
  endproperty

  // The occurrence and trailing repetition endpoints each launch both suffix offsets. Cover
  // sequence consumption retains all four successful tokens, including two at cycle 3.
  c_ranged_suffix_cover: cover property (p_ranged_suffix_cover) ranged_cover_hits++;

  property p_ranged_zero_suffix;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc)[=1:1] ##[0:1] (payload == cyc);
  endproperty

  // Offset zero consumes the occurrence endpoint in the same assertion-clock tick. The later
  // offset remains a separate token but cannot produce a second assertion-property outcome.
  a_ranged_zero_suffix: assert property (p_ranged_zero_suffix) begin
    ranged_zero_passes++;
    ranged_zero_time += $sampled(cyc);
  end else ranged_zero_failures++;

  property p_ranged_suffix_exhausted;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc)[=1:1]
            ##[1:2] (1'b0, record_ranged_exhausted_suffix(payload));
  endproperty

  // The repetition producer closes at cycle 3, but the trailing endpoint's offset-2 token is
  // still pending until cycle 4. Only then may the attempt emit its single failure.
  a_ranged_suffix_exhausted: assert property (p_ranged_suffix_exhausted)
    ranged_exhausted_passes++;
  else begin
    ranged_exhausted_failures++;
    ranged_exhausted_time += $sampled(cyc);
  end

  property p_suffix_or_first_success;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc)[=1:1]
            ##1 ((payload == 1, record_suffix_or(payload))
                 or (payload == 1, record_suffix_or(payload)));
  endproperty

  // Both sequence-or branches complete at cycle 2. An assertion property consumes only one
  // successful endpoint and therefore executes one branch's match item.
  a_suffix_or_first_success: assert property (p_suffix_or_first_success) begin
    suffix_or_passes++;
    suffix_or_time += $sampled(cyc);
  end else suffix_or_failures++;

  property p_suffix_or_cover;
    int payload;
    @(posedge clk) (cyc == 0)
        |-> (occurrence, payload = cyc)[=1:1]
            ##1 ((payload == 1, record_suffix_or_cover(payload))
                 or (payload == 1, record_suffix_or_cover(payload)));
  endproperty

  // The occurrence and trailing repetition endpoints each start both sequence-or branches.
  // Cover consumption publishes all four branch identities instead of merging same-tick bits.
  c_suffix_or_cover: cover property (p_suffix_or_cover) suffix_or_cover_hits++;

  property p_async_disable;
    int payload;
    @(posedge clk) disable iff (rst)
        (cyc == 0) |-> (cyc == 1, payload = cyc,
                        record_disabled_occurrence(payload))[=1:2]
            ##4 (1'b1, record_disabled_suffix(payload));
  endproperty

  a_async_disable: assert property (p_async_disable)
    disabled_passes++;
  else disabled_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 3) rst = 1;
    if (cyc == 8) begin
      `checkd(late_passes, 1);
      `checkd(late_failures, 0);
      `checkd(late_time, 3);
      `checkd(late_occurrence_calls, 2);
      `checkd(late_occurrence_sum, 4);
      `checkd(late_suffix_calls, 1);
      `checkd(late_suffix_sum, 1);

      `checkd(exhausted_passes, 0);
      `checkd(exhausted_failures, 1);
      `checkd(exhausted_time, 5);
      `checkd(exhausted_occurrence_calls, 2);
      `checkd(exhausted_occurrence_sum, 4);
      `checkd(exhausted_suffix_calls, 0);

      `checkd(overlap_passes, 2);
      `checkd(overlap_failures, 0);
      `checkd(overlap_time, 7);
      `checkd(overlap_occurrence_calls, 3);
      `checkd(overlap_occurrence_sum, 8);

      `checkd(next_passes, 1);
      `checkd(next_failures, 0);
      `checkd(next_time, 2);
      `checkd(next_occurrence_calls, 1);
      `checkd(next_occurrence_sum, 2);
      `checkd(next_suffix_calls, 1);

      `checkd(unbounded_passes, 1);
      `checkd(unbounded_failures, 0);
      `checkd(unbounded_time, 4);

      `checkd(cover_hits, 2);
      `checkd(cover_occurrence_calls, 2);
      `checkd(cover_occurrence_sum, 4);
      `checkd(cover_suffix_calls, 2);
      `checkd(cover_suffix_sum, 4);

      `checkd(ranged_passes, 1);
      `checkd(ranged_failures, 0);
      `checkd(ranged_time, 3);
      `checkd(ranged_suffix_calls, 1);
      `checkd(ranged_suffix_sum, 1);

      `checkd(ranged_cover_hits, 4);
      `checkd(ranged_cover_occurrence_calls, 1);
      `checkd(ranged_cover_suffix_calls, 4);
      `checkd(ranged_cover_suffix_sum, 4);

      `checkd(ranged_zero_passes, 1);
      `checkd(ranged_zero_failures, 0);
      `checkd(ranged_zero_time, 1);

      `checkd(ranged_exhausted_passes, 0);
      `checkd(ranged_exhausted_failures, 1);
      `checkd(ranged_exhausted_time, 4);
      `checkd(ranged_exhausted_suffix_calls, 0);

      `checkd(suffix_or_passes, 1);
      `checkd(suffix_or_failures, 0);
      `checkd(suffix_or_time, 2);
      `checkd(suffix_or_calls, 1);

      `checkd(suffix_or_cover_hits, 4);
      `checkd(suffix_or_cover_calls, 4);
      `checkd(suffix_or_cover_sum, 4);

      `checkd(disabled_passes, 0);
      `checkd(disabled_failures, 0);
      `checkd(disabled_occurrence_calls, 1);
      `checkd(disabled_suffix_calls, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
