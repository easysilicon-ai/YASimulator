// DESCRIPTION: Verilator: SVA throughout with goto-repetition endpoint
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
  bit start_pass = 0;
  bit start_fail = 0;
  bit start_overlap = 0;
  bit start_same = 0;
  bit start_nonoverlap = 0;
  bit start_disable = 0;
  bit valid = 0;
  bit ready = 0;
  bit disabled = 0;
  int payload = 0;

  int pass_pass = 0;
  int fail_pass = 0;
  int pass_fail = 0;
  int fail_fail = 0;
  int pass_overlap = 0;
  int fail_overlap = 0;
  int pass_same = 0;
  int fail_same = 0;
  int pass_nonoverlap = 0;
  int fail_nonoverlap = 0;
  int pass_disable = 0;
  int fail_disable = 0;
  int overlap_payload_sum = 0;

  function void record_overlap(int value);
    overlap_payload_sum += value;
  endfunction

  always #1 clk = !clk;

  assert property (@(posedge clk) start_pass |-> valid throughout ready[->1])
    pass_pass++;
  else fail_pass++;

  assert property (@(posedge clk) start_fail |-> valid throughout ready[->1])
    pass_fail++;
  else fail_fail++;

  property p_overlap;
    int origin;
    (start_overlap, origin = payload) |->
        valid throughout (ready, record_overlap(origin))[->1];
  endproperty
  assert property (@(posedge clk) p_overlap)
    pass_overlap++;
  else fail_overlap++;

  assert property (@(posedge clk) start_same |-> valid throughout ready[->1])
    pass_same++;
  else fail_same++;

  assert property (@(posedge clk) start_nonoverlap |=> valid throughout ready[->1])
    pass_nonoverlap++;
  else fail_nonoverlap++;

  assert property (@(posedge clk) disable iff (disabled)
                   start_disable |-> valid throughout ready[->1])
    pass_disable++;
  else fail_disable++;

  initial begin
    $assertvacuousoff;

    // Hold valid until the first ready occurrence.
    @(negedge clk);
    start_pass = 1;
    valid = 1;
    @(negedge clk);
    start_pass = 0;
    @(negedge clk);
    ready = 1;
    @(negedge clk);
    ready = 0;
    valid = 0;

    // Once valid drops, this attempt can no longer match even if ready arrives later.
    @(negedge clk);
    start_fail = 1;
    valid = 1;
    @(negedge clk);
    start_fail = 0;
    valid = 0;
    @(negedge clk);
    ready = 1;
    @(negedge clk);
    ready = 0;

    // Two adjacent starts remain independent until the shared ready endpoint.
    @(negedge clk);
    start_overlap = 1;
    valid = 1;
    payload = 11;
    @(negedge clk);
    payload = 22;
    @(negedge clk);
    start_overlap = 0;
    payload = 99;
    @(negedge clk);
    ready = 1;
    @(negedge clk);
    ready = 0;
    valid = 0;

    // A ready occurrence on the implication start tick is a legal endpoint.
    @(negedge clk);
    start_same = 1;
    valid = 1;
    ready = 1;
    @(negedge clk);
    start_same = 0;
    valid = 0;
    ready = 0;

    // The nonoverlapped consequence begins on the next clock, not on the antecedent tick.
    @(negedge clk);
    start_nonoverlap = 1;
    valid = 0;
    @(negedge clk);
    start_nonoverlap = 0;
    valid = 1;
    ready = 1;
    @(negedge clk);
    valid = 0;
    ready = 0;

    // Cancel one pending attempt, then prove the same assertion can recover.
    @(negedge clk);
    start_disable = 1;
    valid = 1;
    @(negedge clk);
    start_disable = 0;
    @(negedge clk);
    disabled = 1;
    valid = 0;
    @(negedge clk);
    disabled = 0;
    @(negedge clk);
    start_disable = 1;
    valid = 1;
    @(negedge clk);
    start_disable = 0;
    @(negedge clk);
    ready = 1;
    @(negedge clk);
    ready = 0;
    valid = 0;

    repeat (2) @(negedge clk);
    `checkd(pass_pass, 1);
    `checkd(fail_pass, 0);
    `checkd(pass_fail, 0);
    `checkd(fail_fail, 1);
    `checkd(pass_overlap, 2);
    `checkd(fail_overlap, 0);
    `checkd(overlap_payload_sum, 33);
    `checkd(pass_same, 1);
    `checkd(fail_same, 0);
    `checkd(pass_nonoverlap, 1);
    `checkd(fail_nonoverlap, 0);
    `checkd(pass_disable, 1);
    `checkd(fail_disable, 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
