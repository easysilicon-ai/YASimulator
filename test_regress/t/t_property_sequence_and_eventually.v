// DESCRIPTION: Verilator: sequence and followed by strong eventually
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
  int cyc = 0;
  int passes = 0;
  int failures = 0;
  int covers = 0;

  always #1 clk = !clk;
  initial $assertvacuousoff;

  sequence request_a;
    cyc inside {1, 2};
  endsequence

  sequence request_b;
    cyc inside {1, 2};
  endsequence

  // This is the shape used by OpenTitan TL-UL assertions. The two adjacent
  // antecedent matches must start two independent eventuality attempts.
  assert property (@(negedge clk) disable iff (cyc < 1 || cyc > 4)
                   request_a and request_b |=> s_eventually (cyc == 4))
    passes++;
  else failures++;

  cover property (@(negedge clk) disable iff (cyc < 1 || cyc > 4)
                  request_a and request_b |=> s_eventually (cyc == 4))
    covers++;

  always @(posedge clk) begin
    cyc++;
    if (cyc == 6) begin
      `checkd(passes, 2);
      `checkd(failures, 0);
      `checkd(covers, 2);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
