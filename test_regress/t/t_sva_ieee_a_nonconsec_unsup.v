// DESCRIPTION: Verilator: IEEE 1800 nonconsecutive range repetition test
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
    input bit clk
);
  int cyc = 0;
  wire a = (cyc == 1) || (cyc == 3) || (cyc == 5);
  wire finite_done = (cyc == 4) || (cyc == 6);
  wire unbounded_done = cyc == 2;
  int finite_hits = 0;
  int unbounded_hits = 0;

  // SVA-049: The second and third occurrences both produce an endpoint; the trailing !a
  // endpoints are also searched but their following suffix is false in this stimulus.
  c_sva049: cover property (@(posedge clk)
                            (cyc == 0) |-> a[=2:3] ##1 finite_done)
      finite_hits++;

  // SVA-050: An unbounded upper count keeps accepting later occurrences and trailing !a ticks.
  c_sva050: cover property (@(posedge clk)
                            (cyc == 0) |-> a[=1:$] ##1 unbounded_done)
      unbounded_hits++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 9) begin
      `checkd(finite_hits, 2);
      `checkd(unbounded_hits, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
