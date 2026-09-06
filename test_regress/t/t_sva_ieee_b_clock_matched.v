// DESCRIPTION: Verilator: IEEE 1800 cross-clock sequence matched method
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
  bit clk2 = 0;
  bit a = 1;
  bit b = 0;
  int matched_hits = 0;
  int matched_property_hits = 0;
  int matched_default_hits = 0;
  time matched_time = 0;
  time matched_property_time = 0;
  time matched_default_time = 0;

  always #2 clk = !clk;

  default clocking cb @(posedge clk2);
  endclocking

  sequence seq_sva139_source;
    @(posedge clk) a ##1 b;
  endsequence

  sequence seq_sva139_destination;
    @(posedge clk2) seq_sva139_source.matched;
  endsequence

  // SVA-139: A source endpoint persists until the first subsequent destination clock.
  c_sva139: cover sequence (seq_sva139_destination) begin
    matched_hits++;
    matched_time = $time;
  end

  // The equivalent direct property form takes its destination clock from AstPropSpec rather
  // than from a named sequence declaration.
  c_sva139_property: cover property (@(posedge clk2) seq_sva139_source.matched) begin
    matched_property_hits++;
    matched_property_time = $time;
  end

  c_sva139_default: cover property (seq_sva139_source.matched) begin
    matched_default_hits++;
    matched_default_time = $time;
  end

  initial begin
    // Start the sole source attempt at t=2 and complete it at t=6.
    #3 a = 0;
    #2 b = 1;

    // The destination edge at t=6 is simultaneous with the source endpoint and therefore
    // must not consume it.  The endpoint is observed at the subsequent edge at t=8 only.
    #1 clk2 = 1;
    #1 clk2 = 0;
    #1 clk2 = 1;
    #1 clk2 = 0;
    #1 clk2 = 1;
    #1 clk2 = 0;

    `checkd(matched_hits, 1);
    `checkd(matched_time, 8);
    `checkd(matched_property_hits, 1);
    `checkd(matched_property_time, 8);
    `checkd(matched_default_hits, 1);
    `checkd(matched_default_time, 8);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
