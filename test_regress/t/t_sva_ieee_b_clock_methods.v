// DESCRIPTION: Verilator: IEEE 1800 sequence triggered endpoint method
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t;
  bit clk = 0;
  bit a = 1;
  bit b = 0;
  int triggered_hits = 0;
  time trigger_time;

  always #1 clk = !clk;

  sequence seq_sva138;
    @(posedge clk) a ##1 b;
  endsequence

  sequence seq_sva140;
    @(posedge clk) a[*0];
  endsequence

  initial begin
    fork
      #2 b = 1;
    join_none

    // SVA-138: triggered becomes true in Observed at the endpoint and remains true for the
    // rest of the current time step.
    wait (seq_sva138.triggered);
    triggered_hits++;
    trigger_time = $time;
    if (!seq_sva138.triggered) $stop;
    #0;
    if (!seq_sva138.triggered) $stop;

    // It is no longer true after simulation time advances.
    #1;
    if (seq_sva138.triggered) $stop;

    // SVA-140: an empty sequence has no endpoint and must not trigger the method.
    if (seq_sva140.triggered) $stop;
    if (triggered_hits != 1 || trigger_time != 3) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
