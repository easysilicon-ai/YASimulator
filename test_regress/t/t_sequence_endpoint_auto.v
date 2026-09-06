// DESCRIPTION: Verilator: Automatic task arguments to sequence endpoint methods
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define checkd(gotv, expv) \
  do if ((gotv) !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); \
    $stop; \
  end while (0)

module t;
  bit clk = 0;
  bit a = 0;
  bit b = 0;
  int disabled_hits = 0;
  int enabled_hits = 0;
  int enabled_sum = 0;
  bit gate = 0;
  int compound_hits = 0;
  int compound_sum = 0;
  int matched_hits = 0;
  int matched_sum = 0;
  time matched_time_sum = 0;
  int matched_compound_hits = 0;
  int matched_compound_sum = 0;
  int multiple_method_hits = 0;
  int multiple_method_sum = 0;

  always #1 clk = ~clk;

  sequence seq_methods(bit enabled);
    @(posedge clk) a ##1 (b && enabled);
  endsequence

  // Match on the same clock as the source sequence.  A source endpoint published on a
  // destination-clock tick must be consumed on the following tick, not retroactively.
  default clocking cb @(posedge clk);
  endclocking

  task automatic use_method(input bit enabled, input int id);
    wait (seq_methods(enabled).triggered);
    if (enabled) begin
      enabled_hits++;
      enabled_sum += id;
    end else begin
      disabled_hits++;
    end
  endtask

  task automatic use_matched_method(input bit enabled, input int id);
    wait (seq_methods(enabled).matched);
    if (enabled) begin
      matched_hits++;
      matched_sum += id;
      matched_time_sum += $time;
    end else begin
      disabled_hits++;
    end
  endtask

  task automatic use_compound_method(input bit enabled, input int id);
    wait (seq_methods(enabled).triggered && gate);
    if (enabled) begin
      compound_hits++;
      compound_sum += id;
    end else begin
      disabled_hits++;
    end
  endtask

  task automatic use_matched_compound_method(input bit enabled, input int id);
    wait (seq_methods(enabled).matched && gate);
    if (enabled) begin
      matched_compound_hits++;
      matched_compound_sum += id;
    end else begin
      disabled_hits++;
    end
  endtask

  task automatic use_multiple_methods(input bit first_enabled, input bit second_enabled,
                                      input int id);
    wait (seq_methods(first_enabled).triggered || seq_methods(second_enabled).matched);
    multiple_method_hits++;
    multiple_method_sum += id;
  endtask

  initial begin
    // The three monitors must have independent automatic argument/event frames.  In
    // particular, the disabled call must not inherit either enabled caller's value.
    fork
      use_method(1'b0, 100);
      use_method(1'b1, 1);
      use_method(1'b1, 2);
      use_compound_method(1'b0, 200);
      use_compound_method(1'b1, 4);
      use_matched_method(1'b0, 400);
      use_matched_method(1'b1, 8);
      use_matched_method(1'b1, 16);
      use_matched_compound_method(1'b0, 800);
      use_matched_compound_method(1'b1, 32);
      use_multiple_methods(1'b0, 1'b1, 64);
    join_none

    @(negedge clk);
    a = 1;
    @(negedge clk);
    a = 0;
    b = 1;
    repeat (2) @(negedge clk);

    // The first endpoint occurs while gate is false. The compound wait must remain armed and
    // complete only at the second endpoint, when the full expression is true in that slot.
    gate = 1;
    a = 1;
    @(negedge clk);
    a = 0;
    repeat (2) @(negedge clk);

    `checkd(enabled_hits, 2);
    `checkd(enabled_sum, 3);
    `checkd(compound_hits, 1);
    `checkd(compound_sum, 4);
    `checkd(matched_hits, 2);
    `checkd(matched_sum, 24);
    `checkd(matched_time_sum, 14);
    `checkd(matched_compound_hits, 1);
    `checkd(matched_compound_sum, 32);
    `checkd(multiple_method_hits, 1);
    `checkd(multiple_method_sum, 64);
    `checkd(disabled_hits, 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
