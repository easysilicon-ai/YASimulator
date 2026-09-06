// DESCRIPTION: Verilator: EOS semantics of temporal bounded always
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  int cyc = 0;

  task automatic arm_strong;
    a_strong: assert property (
        @(posedge clk) s_always [0:2] (1'b1 |-> ##4 1'b1))
      $display("STRONG_NESTED_PASS_BAD");
    else
      $display("STRONG_NESTED_EOS_FAIL");
  endtask

  task automatic arm_weak;
    a_weak: assert property (
        @(posedge clk) always [0:2] (1'b1 |-> ##4 1'b1))
      $display("WEAK_NESTED_EOS_PASS");
    else
      $display("WEAK_NESTED_FAIL_BAD");
  endtask

  initial begin
    arm_strong();
    arm_weak();
  end

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 1) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end

endmodule
