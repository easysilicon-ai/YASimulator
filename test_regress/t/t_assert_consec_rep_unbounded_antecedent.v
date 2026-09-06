// DESCRIPTION: Verilator: SVA unbounded consecutive implication antecedent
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
  wire a = cyc <= 2;
  wire finite_a = cyc <= 3;
  wire done = cyc == 2;
  wire same_consequent = cyc == 1;
  wire next_consequent = cyc == 2;
  int hits = 0;
  int passes = 0;
  int failures = 0;
  int next_passes = 0;
  int next_failures = 0;
  int min3_passes = 0;
  int min3_failures = 0;
  int min1_passes = 0;
  int min1_failures = 0;
  int finite_passes = 0;
  int finite_failures = 0;
  int finite_next_passes = 0;
  int finite_next_failures = 0;
  int ref_passes = 0;
  int ref_failures = 0;
  int ref_next_passes = 0;
  int ref_next_failures = 0;
  int pending_next = 0;
  int endpoints = 0;
  int run_length[0:99];
  bit active[0:99];

  c_unbounded: cover property (@(posedge clk)
                               (cyc == 0) |-> a[*2:$] ##1 done)
      hits++;

  a_all_endpoints: assert property (@(posedge clk) a[*2:$] |-> same_consequent)
    passes++;
  else failures++;

  a_all_next_endpoints: assert property (@(posedge clk) a[*2:$] |=> next_consequent)
    next_passes++;
  else next_failures++;

  a_min3_endpoints: assert property (@(posedge clk) a[*3:$] |-> same_consequent)
    min3_passes++;
  else min3_failures++;

  a_min1_endpoints: assert property (@(posedge clk) a[+] |-> same_consequent)
    min1_passes++;
  else min1_failures++;

  a_finite_endpoints: assert property (@(posedge clk) finite_a[*1:2] |-> same_consequent)
    finite_passes++;
  else finite_failures++;

  a_finite_next_endpoints: assert property (@(posedge clk) finite_a[*1:2] |=> next_consequent)
    finite_next_passes++;
  else finite_next_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    endpoints = 0;
    if (pending_next != 0) begin
      if (next_consequent) ref_next_passes += pending_next;
      else ref_next_failures += pending_next;
    end
    active[cyc] = 1'b1;
    for (int start = 0; start <= cyc; start++) begin
      if (active[start]) begin
        if (a) begin
          run_length[start]++;
          if (run_length[start] >= 2) begin
            endpoints++;
            if (same_consequent) ref_passes++;
            else ref_failures++;
          end
        end
        else active[start] = 1'b0;
      end
    end
    pending_next = endpoints;
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(hits, 1);
      `checkd(passes, ref_passes);
      `checkd(failures, ref_failures);
      `checkd(next_passes, ref_next_passes);
      `checkd(next_failures, ref_next_failures);
      `checkd(passes, 1);
      `checkd(failures, 2);
      `checkd(next_passes, 1);
      `checkd(next_failures, 2);
      `checkd(min3_passes, 0);
      `checkd(min3_failures, 1);
      `checkd(min1_passes, 2);
      `checkd(min1_failures, 4);
      `checkd(finite_passes, 2);
      `checkd(finite_failures, 5);
      `checkd(finite_next_passes, 2);
      `checkd(finite_next_failures, 5);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
