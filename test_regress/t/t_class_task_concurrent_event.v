// DESCRIPTION: Verilator: Concurrent class tasks with one waiting on an event
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Driver;
  event link_up;
  int background_ticks = 0;
  int transactions = 0;

  task background();
    repeat (4) begin
      #1;
      ++background_ticks;
    end
    ->link_up;
  endtask

  task send_xact();
    @link_up;
    ++transactions;
  endtask
endclass

module t;
  Driver driver;

  initial begin
    driver = new;
    fork
      driver.background();
      driver.send_xact();
    join
    `checkd(driver.background_ticks, 4);
    `checkd(driver.transactions, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
