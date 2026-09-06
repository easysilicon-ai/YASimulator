// DESCRIPTION: Verilator: IEEE 1800 SVA assertion-control matrix B tests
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
  bit done = 0;
  int concurrent_fails = 0;
  int immediate_passes = 0;
  int immediate_fails = 0;

  always #1 clk = ~clk;

  a_controlled: assert property (@(posedge clk) start |-> ##1 done)
  else concurrent_fails++;

  initial begin
    $asserton;

    // SVA-154: Kill an active attempt; it must never mature an action.
    @(negedge clk) start = 1;
    @(negedge clk) begin
      start = 0;
      $assertkill;
      $asserton;
    end
    @(posedge clk);
    #1 `checkd(concurrent_fails, 0);

    // An enabled attempt is allowed to fail once as the control reference.
    @(negedge clk) start = 1;
    @(negedge clk) start = 0;
    @(posedge clk);
    #1 `checkd(concurrent_fails, 1);

    // SVA-153: $assertoff suppresses new attempts and $asserton re-enables them.
    $assertoff;
    @(negedge clk) start = 1;
    @(negedge clk) start = 0;
    @(posedge clk);
    #1 `checkd(concurrent_fails, 1);
    $asserton;

    // SVA-155: Pass and fail actions can be controlled independently.
    $assertcontrol(7, 2, 1);
    assert (1'b1) immediate_passes++;
    else `stop;
    `checkd(immediate_passes, 0);
    $assertcontrol(6, 2, 1);
    assert (1'b1) immediate_passes++;
    else `stop;
    `checkd(immediate_passes, 1);

    $assertcontrol(9, 2, 1);
    assert (1'b0) `stop;
    else immediate_fails++;
    `checkd(immediate_fails, 0);
    $assertcontrol(8, 2, 1);
    assert (1'b0) `stop;
    else immediate_fails++;
    `checkd(immediate_fails, 1);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
