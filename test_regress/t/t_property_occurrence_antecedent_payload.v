// DESCRIPTION: Verilator: SVA goto/nonconsecutive antecedent endpoint payload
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
  wire occurrence = cyc == 1 || cyc == 2;
  int goto_passes = 0;
  int goto_failures = 0;
  int goto_exact_passes = 0;
  int goto_exact_failures = 0;
  int goto_ranged_passes = 0;
  int goto_ranged_failures = 0;
  int noncons_passes = 0;
  int noncons_failures = 0;
  int noncons_exact_passes = 0;
  int noncons_exact_failures = 0;
  int noncons_ranged_passes = 0;
  int noncons_ranged_failures = 0;

  property p_goto_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[->1:$] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_goto_payload: assert property (p_goto_payload)
    goto_passes++;
  else goto_failures++;

  property p_goto_exact_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[->2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_goto_exact_payload: assert property (p_goto_exact_payload)
    goto_exact_passes++;
  else goto_exact_failures++;

  property p_goto_ranged_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[->1:2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_goto_ranged_payload: assert property (p_goto_ranged_payload)
    goto_ranged_passes++;
  else goto_ranged_failures++;

  property p_noncons_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[=1:$] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_noncons_payload: assert property (p_noncons_payload)
    noncons_passes++;
  else noncons_failures++;

  property p_noncons_exact_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[=2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_noncons_exact_payload: assert property (p_noncons_exact_payload)
    noncons_exact_passes++;
  else noncons_exact_failures++;

  property p_noncons_ranged_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 5)
        (occurrence, endpoint = cyc)[=1:2] |=> 1'b1 ##1 (cyc == endpoint + 2);
  endproperty

  a_noncons_ranged_payload: assert property (p_noncons_ranged_payload)
    noncons_ranged_passes++;
  else noncons_ranged_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 7) begin
      `checkd(goto_passes, 5);
      `checkd(goto_failures, 0);
      `checkd(goto_exact_passes, 2);
      `checkd(goto_exact_failures, 0);
      `checkd(goto_ranged_passes, 5);
      `checkd(goto_ranged_failures, 0);
      `checkd(noncons_passes, 5);
      `checkd(noncons_failures, 0);
      `checkd(noncons_exact_passes, 2);
      `checkd(noncons_exact_failures, 0);
      `checkd(noncons_ranged_passes, 5);
      `checkd(noncons_ranged_failures, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
