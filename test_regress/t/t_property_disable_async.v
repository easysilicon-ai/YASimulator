// DESCRIPTION: Verilator: disable iff asynchronously cancels process-backed assertion attempts
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit rst = 0;
  bit start = 1;
  bit done = 0;

  always #5 clk = !clk;

  // The local match item selects the process-backed assertion path.  The disable edge occurs
  // between assertion clocks and simulation ends before the process could resume naturally.
  // A suspended attempt must be canceled immediately and must not become a strong EOS failure.
  property process_backed;
    int captured;
    @(posedge clk) disable iff (rst)
        strong ((start, captured = 1) ##5 (done && captured == 1));
  endproperty

  a_process_backed: assert property (process_backed)
  else $display("ASYNC_DISABLE_EOS_BAD");

  initial begin
    @(posedge clk);
    #1 start = 0;
    #1 rst = 1;
    #0;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
