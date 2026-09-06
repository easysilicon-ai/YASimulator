// DESCRIPTION: Verilator: SVA sequence value-change clocking event
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;
  bit armed;
  int direct_hits = 0;
  int event_hits = 0;
  int sequence_hits = 0;

  sequence changed_clock_s;
    @(clk) armed;
  endsequence

  cover property (@(clk) armed) direct_hits++;
  cover property (changed_clock_s) sequence_hits++;

  initial begin
    forever begin
      @changed_clock_s;
      event_hits++;
    end
  end

  initial begin
    #1;
    armed = 1;
    #1;
    repeat (6) begin
      clk = ~clk;
      #1;
    end
    if (direct_hits != 6 || sequence_hits != 6 || event_hits != 6) begin
      $write("%%Error: direct=%0d sequence=%0d event=%0d\n", direct_hits, sequence_hits,
             event_hits);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
