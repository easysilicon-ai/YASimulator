// DESCRIPTION: Verilator: SVA consecutive antecedent endpoint payload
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
  wire run = cyc == 1 || cyc == 2;
  int exact_passes = 0;
  int exact_failures = 0;
  int ranged_passes = 0;
  int ranged_failures = 0;
  int unbounded_passes = 0;
  int unbounded_failures = 0;

  property p_exact_payload;
    int endpoint;
    @(posedge clk) (run, endpoint = cyc)[*2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_exact_payload: assert property (p_exact_payload)
    exact_passes++;
  else exact_failures++;

  property p_ranged_payload;
    int endpoint;
    @(posedge clk) (run, endpoint = cyc)[*1:2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_ranged_payload: assert property (p_ranged_payload)
    ranged_passes++;
  else ranged_failures++;

  property p_unbounded_payload;
    int endpoint;
    @(posedge clk) (run, endpoint = cyc)[*1:$] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_unbounded_payload: assert property (p_unbounded_payload)
    unbounded_passes++;
  else unbounded_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(exact_passes, 1);
      `checkd(exact_failures, 0);
      `checkd(ranged_passes, 3);
      `checkd(ranged_failures, 0);
      `checkd(unbounded_passes, 3);
      `checkd(unbounded_failures, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
