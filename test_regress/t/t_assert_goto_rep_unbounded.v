// DESCRIPTION: Verilator: SVA unbounded goto repetition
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
  int ref_passes = 0;
  int ref_failures = 0;
  int ref_next_passes = 0;
  int ref_next_failures = 0;
  int pending_next = 0;
  int endpoints = 0;
  int occurrence_count[0:99];

  // SVA-047: Every occurrence count at or above the lower bound is an endpoint. Only the first
  // endpoint has a true concatenated suffix in this stimulus, so exactly one match is expected.
  c_sva047: cover property (@(posedge clk)
                            (cyc == 0) |-> a[->1:$] ##1 done)
      hits++;

  a_all_endpoints: assert property (@(posedge clk) a[->1:$] |-> same_consequent)
    passes++;
  else failures++;

  a_all_next_endpoints: assert property (@(posedge clk) a[->1:$] |=> next_consequent)
    next_passes++;
  else next_failures++;

  a_min2_endpoints: assert property (@(posedge clk) a[->2:$] |-> same_consequent)
    min2_passes++;
  else min2_failures++;

  a_finite_endpoints: assert property (@(posedge clk) finite_a[->1:2] |-> same_consequent)
    finite_passes++;
  else finite_failures++;

  a_finite_next_endpoints: assert property (@(posedge clk) finite_a[->1:2] |=> next_consequent)
    finite_next_passes++;
  else finite_next_failures++;

  a_exact_endpoints: assert property (@(posedge clk) finite_a[->1] |-> same_consequent)
    exact_passes++;
  else exact_failures++;

  a_exact_next_endpoints: assert property (@(posedge clk) finite_a[->1] |=> next_consequent)
    exact_next_passes++;
  else exact_next_failures++;

  a_exact2_endpoints: assert property (@(posedge clk) finite_a[->2] |-> same_consequent)
    exact2_passes++;
  else exact2_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    endpoints = 0;
    if (pending_next != 0) begin
      if (next_consequent) ref_next_passes += pending_next;
      else ref_next_failures += pending_next;
    end
    // The attempt that starts on this tick can consume an occurrence immediately.
    for (int start = 0; start <= cyc; start++) begin
      if (a) begin
        occurrence_count[start]++;
        if (occurrence_count[start] >= 1) begin
          endpoints++;
          if (same_consequent) ref_passes++;
          else ref_failures++;
        end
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
      `checkd(failures, 4);
      `checkd(next_passes, 2);
      `checkd(next_failures, 4);
      `checkd(min2_passes, 0);
      `checkd(min2_failures, 2);
      `checkd(finite_passes, 2);
      `checkd(finite_failures, 8);
      `checkd(finite_next_passes, 2);
      `checkd(finite_next_failures, 8);
      `checkd(exact_passes, 2);
      `checkd(exact_failures, 4);
      `checkd(exact_next_passes, 2);
      `checkd(exact_next_failures, 4);
      `checkd(exact2_passes, 0);
      `checkd(exact2_failures, 4);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
