// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class waiter;
  bit entered;
  bit inner_returned;
  bit body_returned;

  task inner();
    entered = 1'b1;
    wait (0);
    inner_returned = 1'b1;
  endtask

  task body();
    inner();
    body_returned = 1'b1;
  endtask
endclass

module t;
  initial begin
    waiter object;
    waiter teardown_object;
    bit caller_returned;
    bit timeout_won;
    object = new;
    caller_returned = 1'b0;
    timeout_won = 1'b0;
    fork
      begin
        object.body();
        caller_returned = 1'b1;
      end
      begin
        #5;
        timeout_won = 1'b1;
      end
    join_any
    disable fork;
    `checkd(object.entered, 1);
    `checkd(object.inner_returned, 0);
    `checkd(object.body_returned, 0);
    `checkd(caller_returned, 0);
    `checkd(timeout_won, 1);

    // Leave a wait(0) process alive intentionally. Model destruction must break the process/frame
    // ownership cycle and destroy the complete coroutine continuation chain.
    teardown_object = new;
    fork
      teardown_object.body();
    join_none
    wait (teardown_object.entered);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
