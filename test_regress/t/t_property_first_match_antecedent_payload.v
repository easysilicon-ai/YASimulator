// DESCRIPTION: Verilator: SVA first_match antecedent endpoint payload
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
  wire start = cyc == 1 || cyc == 2;
  wire endpoint = cyc == 3 || cyc == 4;
  int payload_calls = 0;
  int payload_sum = 0;
  int hits = 0;
  int assertion_passes = 0;
  int assertion_failures = 0;

  function void record_payload(int value);
    payload_calls++;
    payload_sum += value;
  endfunction

  property p_first_antecedent;
    int origin = cyc;
    int selected;
    @(posedge clk)
        first_match(start ##[1:2] endpoint, selected = cyc)
        |=> 1'b1 ##1 ((cyc == selected + 2), record_payload(origin));
  endproperty

  c_first_antecedent: cover property (p_first_antecedent) hits++;

  property p_first_antecedent_assert;
    int selected;
    @(posedge clk)
        first_match(start ##[1:2] endpoint, selected = cyc)
        |=> 1'b1 ##1 (cyc == selected + 2);
  endproperty

  a_first_antecedent: assert property (p_first_antecedent_assert)
    assertion_passes++;
  else assertion_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 8) begin
      // Starts 1 and 2 both select endpoint 3. The latter endpoint at cycle 4 is discarded.
      `checkd(hits, 2);
      `checkd(payload_calls, 2);
      // The overlapping attempts retain their independent property initializer values 1 and 2.
      `checkd(payload_sum, 3);
      `checkd(assertion_passes, 2);
      `checkd(assertion_failures, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
