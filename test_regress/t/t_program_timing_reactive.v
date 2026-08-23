// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

program t;
   process suspended_process;
   bit suspended_entered;
   bit suspended_done;

   task automatic suspend_self();
      suspended_process = process::self();
      suspended_entered = 1'b1;
      suspended_process.suspend();
      suspended_done = 1'b1;
   endtask

   initial begin
      fork
         suspend_self();
      join_none
      wait (suspended_entered);
      #1;
      if (suspended_process.status() != process::SUSPENDED) $stop;
      suspended_process.resume();
      // process::resume() queues work for Reactive; it must not recurse into the target here.
      if (suspended_done) $stop;
      if (suspended_process.status() != process::WAITING) $stop;
      #1;
      if (!suspended_done) $stop;
      if (suspended_process.status() != process::FINISHED) $stop;
      $display("*-* All Finished *-*");
      $finish;
   end
endprogram
