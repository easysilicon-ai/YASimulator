// DESCRIPTION: Verilator: SVA unbounded first_match antecedent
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
  wire start = cyc == 1 || cyc == 4;
  wire endpoint = cyc == 5 || cyc == 7;
  wire disabled = cyc == 3;
  wire start_earliest = cyc == 12;
  wire endpoint_earliest = cyc == 14 || cyc == 16;
  int selected_calls = 0;
  int selected_sum = 0;
  int origin_sum = 0;
  int hits = 0;
  int assertion_passes = 0;
  int assertion_failures = 0;
  int earliest_passes = 0;
  int earliest_failures = 0;
  int earliest_calls = 0;
  int earliest_sum = 0;

  function void record_selected(int selected, int origin);
    selected_calls++;
    selected_sum += selected;
    origin_sum += origin;
  endfunction

  function void record_earliest(int selected);
    earliest_calls++;
    earliest_sum += selected;
  endfunction

  property p_unbounded_first;
    int origin = cyc;
    int selected;
    @(posedge clk) disable iff (disabled)
        first_match(start ##[2:$] endpoint, selected = cyc)
        |=> 1'b1 ##1 ((cyc == selected + 2), record_selected(selected, origin));
  endproperty

  c_unbounded_first: cover property (p_unbounded_first) hits++;

  property p_unbounded_first_assert;
    int selected;
    @(posedge clk) disable iff (disabled)
        first_match(start ##[2:$] endpoint, selected = cyc)
        |=> 1'b1 ##1 (cyc == selected + 2);
  endproperty

  a_unbounded_first: assert property (p_unbounded_first_assert)
    assertion_passes++;
  else assertion_failures++;

  // Both cycles 14 and 16 are legal sequence endpoints.  first_match must publish only the
  // earliest one; publishing every endpoint would produce an extra outcome and action.
  property p_earliest_observable;
    int selected;
    @(posedge clk)
        first_match(start_earliest ##[1:$] endpoint_earliest, selected = cyc)
        |=> 1'b1 ##1 ((selected == 14), record_earliest(selected));
  endproperty

  a_earliest_observable: assert property (p_earliest_observable)
    earliest_passes++;
  else earliest_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 20) begin
      // The cycle-1 attempt is canceled at cycle 3. The cycle-4 attempt selects endpoint 7;
      // endpoint 5 is before its lower bound and cannot complete it.
      `checkd(hits, 1);
      `checkd(assertion_passes, 1);
      `checkd(assertion_failures, 0);
      `checkd(selected_calls, 1);
      `checkd(selected_sum, 7);
      `checkd(origin_sum, 4);
      `checkd(earliest_passes, 1);
      `checkd(earliest_failures, 0);
      `checkd(earliest_calls, 1);
      `checkd(earliest_sum, 14);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
