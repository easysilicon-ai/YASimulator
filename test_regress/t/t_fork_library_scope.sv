// DESCRIPTION: Verilator: Library dynamic frames retain their lexical class owner
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  initial begin
    fork_library::Worker#(1) first;
    fork_library::Worker#(2) second;
`ifdef ADD_WORKER
    fork_library::Worker#(3) extra;
    extra = new;
    extra.start();
`endif
    first = new;
    second = new;
    first.start();
    second.start();
    #2;
    if (fork_library::results[1] != 11) $stop;
    if (fork_library::results[2] != 12) $stop;
`ifdef ADD_WORKER
    if (fork_library::results[3] != 13) $stop;
`endif
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
