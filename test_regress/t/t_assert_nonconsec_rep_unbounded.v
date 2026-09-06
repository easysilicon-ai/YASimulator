// DESCRIPTION: Verilator: SVA unbounded nonconsecutive implication antecedent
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
  wire a = (cyc == 1) || (cyc == 3);
  wire finite_a = (cyc == 1) || (cyc == 3) || (cyc == 5);
  wire direct_start = (cyc == 0) || (cyc == 1);
  wire direct_occurrence = cyc == 2;
  wire payload_occurrence = (cyc == 2) || (cyc == 3);
  wire done = cyc == 2;
  wire same_consequent = cyc == 1;
  wire next_consequent = cyc == 2;
  int hits = 0;
  int passes = 0;
  int failures = 0;
  int next_passes = 0;
  int next_failures = 0;
  int min2_passes = 0;
  int min2_failures = 0;
  int finite_passes = 0;
  int finite_failures = 0;
  int finite_next_passes = 0;
  int finite_next_failures = 0;
  int exact_passes = 0;
  int exact_failures = 0;
  int exact_next_passes = 0;
  int exact_next_failures = 0;
  int exact2_passes = 0;
  int exact2_failures = 0;
  int direct_range_passes = 0;
  int direct_range_failures = 0;
  int direct_range_time = 0;
  int direct_exact_passes = 0;
  int direct_exact_failures = 0;
  int direct_exact_time = 0;
  int direct_payload_passes = 0;
  int direct_payload_failures = 0;
  int direct_payload_time = 0;
  int direct_payload_calls = 0;
  int direct_payload_sum = 0;
  int direct_start_sample_passes = 0;
  int direct_start_sample_failures = 0;
  int direct_start_sample_time = 0;
  int ref_passes = 0;
  int ref_failures = 0;
  int ref_next_passes = 0;
  int ref_next_failures = 0;
  int pending_next = 0;
  int endpoints = 0;
  int occurrence_count[0:99];

  function automatic void record_direct_payload(input int value);
    direct_payload_calls++;
    direct_payload_sum += value;
  endfunction

  // SVA-050: The first accepted occurrence and every later sample are endpoints because an
  // unbounded nonconsecutive repetition permits both another occurrence and a trailing !a.
  c_sva050: cover property (@(posedge clk)
                            (cyc == 0) |-> a[=1:$] ##1 done)
      hits++;

  a_all_endpoints: assert property (@(posedge clk) a[=1:$] |-> same_consequent)
    passes++;
  else failures++;

  a_all_next_endpoints: assert property (@(posedge clk) a[=1:$] |=> next_consequent)
    next_passes++;
  else next_failures++;

  a_min2_endpoints: assert property (@(posedge clk) a[=2:$] |-> same_consequent)
    min2_passes++;
  else min2_failures++;

  a_finite_endpoints: assert property (@(posedge clk) finite_a[=1:2] |-> same_consequent)
    finite_passes++;
  else finite_failures++;

  a_finite_next_endpoints: assert property (@(posedge clk) finite_a[=1:2] |=> next_consequent)
    finite_next_passes++;
  else finite_next_failures++;

  a_exact_endpoints: assert property (@(posedge clk) finite_a[=1] |-> same_consequent)
    exact_passes++;
  else exact_failures++;

  a_exact_next_endpoints: assert property (@(posedge clk) finite_a[=1] |=> next_consequent)
    exact_next_passes++;
  else exact_next_failures++;

  a_exact2_endpoints: assert property (@(posedge clk) finite_a[=2] |-> same_consequent)
    exact2_passes++;
  else exact2_failures++;

  // A direct sequence property consumes its first successful endpoint. Therefore [=1:2]
  // and [=1] must resolve the same two overlapping starts on the same sampled tick; the range
  // must not publish a second property outcome merely because it has another legal count.
  a_direct_range: assert property (@(posedge clk) direct_start |-> direct_occurrence[=1:2]) begin
    direct_range_passes++;
    direct_range_time += $sampled(cyc);
  end else direct_range_failures++;

  a_direct_exact_ref: assert property (@(posedge clk) direct_start |-> direct_occurrence[=1]) begin
    direct_exact_passes++;
    direct_exact_time += $sampled(cyc);
  end else direct_exact_failures++;

  property p_direct_range_payload;
    int origin;
    int matched_value;
    @(posedge clk) (direct_start, origin = cyc)
        |-> (payload_occurrence && cyc == origin + 2,
             matched_value = cyc, record_direct_payload(matched_value))[=1:2];
  endproperty

  // The cycle-0 attempt matches at cycle 2 and the cycle-1 attempt matches at cycle 3. A
  // module-shared origin would move both reports to the same cycle.
  a_direct_range_payload: assert property (p_direct_range_payload) begin
    direct_payload_passes++;
    direct_payload_time += $sampled(cyc);
  end else direct_payload_failures++;

  // The empty-prefix form of the occurrence search can consume cycle 0 on the attempt's own
  // start tick; the empty trailing suffix makes that tick a legal [=1] endpoint.
  a_direct_start_sample: assert property (@(posedge clk)
      (cyc == 0) |-> (cyc == 0 || cyc == 1)[=1]) begin
    direct_start_sample_passes++;
    direct_start_sample_time += $sampled(cyc);
  end else direct_start_sample_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    endpoints = 0;
    if (pending_next != 0) begin
      if (next_consequent) ref_next_passes += pending_next;
      else ref_next_failures += pending_next;
    end
    for (int start = 0; start <= cyc; start++) begin
      if (a) occurrence_count[start]++;
      if (occurrence_count[start] >= 1) begin
        endpoints++;
        if (same_consequent) ref_passes++;
        else ref_failures++;
      end
    end
    pending_next = endpoints;
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 7) begin
      `checkd(hits, 1);
      `checkd(passes, ref_passes);
      `checkd(failures, ref_failures);
      `checkd(next_passes, ref_next_passes);
      `checkd(next_failures, ref_next_failures);
      `checkd(passes, 2);
      `checkd(failures, 18);
      `checkd(next_passes, 2);
      `checkd(next_failures, 14);
      `checkd(min2_passes, 0);
      `checkd(min2_failures, 8);
      `checkd(finite_passes, 2);
      `checkd(finite_failures, 18);
      `checkd(finite_next_passes, 2);
      `checkd(finite_next_failures, 14);
      `checkd(exact_passes, 2);
      `checkd(exact_failures, 10);
      `checkd(exact_next_passes, 2);
      `checkd(exact_next_failures, 8);
      `checkd(exact2_passes, 0);
      `checkd(exact2_failures, 8);
      `checkd(direct_range_passes, 2);
      `checkd(direct_range_failures, 0);
      `checkd(direct_range_time, direct_exact_time);
      `checkd(direct_range_passes, direct_exact_passes);
      `checkd(direct_range_failures, direct_exact_failures);
      `checkd(direct_payload_passes, 2);
      `checkd(direct_payload_failures, 0);
      `checkd(direct_payload_time, 5);
      `checkd(direct_payload_calls, 2);
      `checkd(direct_payload_sum, 5);
      `checkd(direct_start_sample_passes, 1);
      `checkd(direct_start_sample_failures, 0);
      `checkd(direct_start_sample_time, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
