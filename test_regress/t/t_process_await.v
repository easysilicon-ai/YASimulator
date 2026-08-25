// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t;

  bit clk = 0;
  always #5 clk = ~clk;

  int n_awaited = 0;

  process prod1;
  process prod2;

  initial begin
    fork
      // Producer finishing at time 25
      begin : P1
        prod1 = process::self();
        repeat (3) @(posedge clk);
      end
      // Producer finishing at time 45
      begin : P2
        prod2 = process::self();
        repeat (5) @(posedge clk);
      end
      // Await a process that finishes later; must wake up on its completion
      begin : C1
        prod1.await();
        if (prod1.status() != process::FINISHED) $stop;
        `checkd($time, 25);
        n_awaited++;
      end
      // Two waiters awaiting the same process
      begin : C2
        prod2.await();
        if (prod2.status() != process::FINISHED) $stop;
        `checkd($time, 45);
        n_awaited++;
      end
      begin : C3
        prod2.await();
        if (prod2.status() != process::FINISHED) $stop;
        `checkd($time, 45);
        n_awaited++;
      end
    join

    // Await an already-finished process; must return without blocking
    prod1.await();
    `checkd($time, 45);
    n_awaited++;

    // Await a process that gets killed by another process
    begin
      process victim;
      fork
        begin : V
          victim = process::self();
          #1000;
          $stop;  // unreachable, victim is killed at time 55
        end
        begin : K
          #10;
          victim.kill();
        end
        begin : W
          #1;
          victim.await();
          if (victim.status() != process::KILLED) $stop;
          `checkd($time, 55);
          n_awaited++;
        end
      join
    end

    `checkd(n_awaited, 5);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
