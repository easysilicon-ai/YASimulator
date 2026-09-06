// DESCRIPTION: Verilator: IEEE 1800 automatic sequence-method actual
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t(input clk, input a, input b);
  sequence seq_methods(bit enabled);
    @(posedge clk) a ##1 (b && enabled);
  endsequence

  task automatic use_method(input bit enabled);
    // The endpoint monitor and its typed actual belong to this task invocation.  The executable
    // wait-based regression checks independent reentrant frames; this source additionally keeps
    // the immediate-expression form in compile coverage.
    if (seq_methods(enabled).triggered) $display("BAD");
  endtask

  initial use_method(1'b1);
endmodule
