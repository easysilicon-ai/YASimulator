// DESCRIPTION: Verilator: many idle class-owned event waiters
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class DynamicWaiter;
  event wake;
  int unsigned wake_count;

  task automatic wait_once;
    @wake;
    ++wake_count;
  endtask
endclass

module t;
  localparam int N_WAITERS = 48;
  DynamicWaiter waiters[N_WAITERS];
  int steps = 200;

  initial begin
    void'($value$plusargs("steps=%d", steps));
    for (int i = 0; i < N_WAITERS; ++i) waiters[i] = new;
    for (int i = 0; i < N_WAITERS; ++i) begin
      automatic int index = i;
      fork
        waiters[index].wait_once();
      join_none
    end

    #1;
    repeat (steps) #1;
    for (int i = 0; i < N_WAITERS; ++i) ->waiters[i].wake;
    #1;
    for (int i = 0; i < N_WAITERS; ++i) `checkd(waiters[i].wake_count, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
