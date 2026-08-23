// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  process worker;
  process early_resume;
  process self_suspender;
  int ticks;
  bit early_resume_done;
  bit self_suspend_entered;
  bit self_suspend_done;

  task worker_body();
    worker = process::self();
    forever begin
      #1;
      ticks++;
    end
  endtask

  task early_resume_body();
    early_resume = process::self();
    #10;
    early_resume_done = 1'b1;
  endtask

  task self_suspend_body();
    self_suspender = process::self();
    self_suspend_entered = 1'b1;
    self_suspender.suspend();
    self_suspend_done = 1'b1;
  endtask

  initial begin
    int frozen;
    fork
      worker_body();
    join_none
    wait (worker != null);
    #3;
    worker.suspend();
    worker.suspend();
    `checkd(worker.status(), process::SUSPENDED);
    frozen = ticks;
    #3;
    `checkd(ticks, frozen);
    worker.resume();
    `checkd(worker.status(), process::WAITING);
    worker.resume();
    `checkd(worker.status(), process::WAITING);
    #2;
    `checkd(ticks > frozen, 1);
    worker.kill();
    worker.resume();
    worker.suspend();
    `checkd(worker.status(), process::KILLED);
    frozen = ticks;
    #3;
    `checkd(ticks, frozen);
    worker.await();

    fork
      early_resume_body();
    join_none
    wait (early_resume != null);
    #1;
    early_resume.suspend();
    `checkd(early_resume.status(), process::SUSPENDED);
    #1;
    early_resume.resume();
    `checkd(early_resume.status(), process::WAITING);
    #9;
    `checkd(early_resume_done, 1);
    `checkd(early_resume.status(), process::FINISHED);

    fork
      self_suspend_body();
    join_none
    wait (self_suspend_entered);
    #1;
    `checkd(self_suspender.status(), process::SUSPENDED);
    `checkd(self_suspend_done, 0);
    self_suspender.resume();
    `checkd(self_suspend_done, 0);
    `checkd(self_suspender.status(), process::WAITING);
    #0;
    `checkd(self_suspend_done, 1);
    `checkd(self_suspender.status(), process::FINISHED);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
