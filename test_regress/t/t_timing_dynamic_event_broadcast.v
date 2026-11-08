// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class EventOwner;
  event wake;

  task wait_trigger();
    @wake;
  endtask

  function void trigger();
    ->wake;
  endfunction
endclass

class ForkWaiter;
  EventOwner tx_done;
  event reset_drop;
  event fault;
  event incomplete;
  event preempt;
  int returns = 0;

  task send_xact();
    fork begin
      fork
        begin @reset_drop; end
        begin @fault; end
        begin tx_done.wait_trigger(); end
        begin @incomplete; end
        begin @preempt; end
      join_any
      disable fork;
    end join
    returns++;
  endtask
endclass

module t;
  EventOwner source;
  ForkWaiter driver;
  int monitor_hits = 0;
  bit sequence_done = 0;

  initial begin
    source = new;
    driver = new;
    driver.tx_done = source;
    fork
      begin
        driver.send_xact();
        driver.send_xact();
        sequence_done = 1;
      end
      begin
        repeat (2) begin
          source.wait_trigger();
          monitor_hits++;
        end
      end
      begin
        #1 source.trigger();
        #1;
        `checkd(driver.returns, 1);
        `checkd(monitor_hits, 1);
        source.trigger();
      end
    join
    `checkd(driver.returns, 2);
    `checkd(monitor_hits, 2);
    `checkd(sequence_done, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
