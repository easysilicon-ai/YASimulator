// DESCRIPTION: Verilator: Per-attempt property-local payload across a ranged delay
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int cyc = 0;
  int pass_hits = 0;
  int cover_hits = 0;
  int nonoverlap_pass_hits = 0;
  int nonoverlap_cover_hits = 0;

  property captured_range;
    int saved;
    @(posedge clk) ((cyc inside {[2:5]}), saved = cyc) |->
                   ##[1:3] (cyc == saved + 2);
  endproperty

  assert property (captured_range) pass_hits++;
  else $error("ranged property-local payload was overwritten");
  cover property (captured_range) cover_hits++;

  property captured_nonoverlap_range;
    int saved;
    @(posedge clk) ((cyc inside {[2:5]}), saved = cyc) |=>
                   ##[1:3] (cyc == saved + 3);
  endproperty

  assert property (captured_nonoverlap_range) nonoverlap_pass_hits++;
  else $error("non-overlapped ranged payload was overwritten");
  cover property (captured_nonoverlap_range) nonoverlap_cover_hits++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 12) begin
      if (pass_hits != 4 || cover_hits != 4 || nonoverlap_pass_hits != 4
          || nonoverlap_cover_hits != 4) begin
        $write("%%Error: overlap=%0d/%0d nonoverlap=%0d/%0d expected=4/4/4/4\n",
               pass_hits, cover_hits, nonoverlap_pass_hits, nonoverlap_cover_hits);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
