// DESCRIPTION: Verilator: Intersect with a throughout operand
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
  bit start = 0;
  bit guard = 0;
  bit lhs_start = 0;
  bit lhs_end = 0;
  bit rhs_start = 0;
  bit rhs_end = 0;
  int cyc = 0;
  int passes = 0;
  int fails = 0;
  int prefix_items = 0;
  int endpoint_items = 0;
  int control_passes = 0;
  int control_fails = 0;

  function void record_prefix_item();
    prefix_items++;
  endfunction

  function void record_endpoint_item();
    endpoint_items++;
  endfunction

  initial begin
    $assertpasson;
    $assertvacuousoff(0);
    forever #1 clk = ~clk;
  end

  // The ranged right operand has endpoints at offsets 0, 1, and 2.  Intersect selects only
  // offset 1, which is the fixed length of the throughout operand.  The first attempt keeps
  // guard true at both samples and passes; the second drops it only at the endpoint and fails.
  // Both attempts execute the prefix match item, but a failed final throughout guard must
  // suppress the endpoint match item before the intersect endpoint is published.
  assert property (@(posedge clk) start |->
      ((guard throughout
          ((1'b1, record_prefix_item()) ##1 (1'b1, record_endpoint_item()))) intersect
       (1'b1 ##[0:2] 1'b1)))
    passes++;
  else fails++;

  assert property (@(posedge clk) start |-> 1'b1 ##1 1'b1)
    control_passes++;
  else control_fails++;

`ifdef TEST_VERBOSE
  always @(posedge clk) begin
    $write("cyc=%0d start=%0b guard=%0b lhs=%0b/%0b rhs=%0b/%0b pass=%0d fail=%0d ctl=%0d/%0d\n",
           cyc, start, guard, lhs_start, lhs_end, rhs_start, rhs_end, passes, fails,
           control_passes, control_fails);
  end
`endif

  always @(negedge clk) begin
    ++cyc;
    start = cyc == 1 || cyc == 4;
    guard = cyc == 1 || cyc == 2 || cyc == 4;
    lhs_start = start;
    lhs_end = cyc == 2 || cyc == 5;
    rhs_start = start;
    rhs_end = cyc == 2 || cyc == 5;
    if (cyc == 7) begin
      `checkd(passes, 1);
      `checkd(fails, 1);
      `checkd(prefix_items, 2);
      `checkd(endpoint_items, 1);
      `checkd(control_passes, 2);
      `checkd(control_fails, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
