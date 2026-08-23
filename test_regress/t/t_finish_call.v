// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
   class Job;
      virtual function void check();
         $display("%m");
      endfunction
   endclass

   Job job;
   bit did_finish;
   bit did_more;

   class Finisher;
      virtual function void finish_now();
      endfunction
   endclass

   class DerivedFinisher extends Finisher;
      virtual function void finish_now();
         did_finish = 1;
         $finish;
      endfunction
   endclass

   class Worker;
      Job queue[$];
      Finisher finisher;

      virtual function void push();
         Job new_job;
         new_job = new;
         queue.push_back(new_job);
      endfunction

      virtual function void work();
         if (queue.size() == 0) begin
            finisher.finish_now();
         end
         did_more = 1;
         job = queue.pop_front();
         job.check();
      endfunction

      virtual function string finish_name();
         finisher.finish_now();
         return "finished";
      endfunction

      virtual function void finish_in_with();
         queue.sort with (finish_name());
         did_more = 1;
      endfunction
   endclass

   class Base;
      function new(int x);
      endfunction

      virtual function int cov(int m);
         if (m == -1) $finish;
         return m + 1;
      endfunction
   endclass

   // Check a mayFinish value-returning function called in an expression
   // (super.new argument) emits a lambda with a declared return type
   class Derived extends Base;
      function new();
         super.new(cov(5));
      endfunction
   endclass

   task automatic finish_from_task(Worker worker);
      worker.finish_in_with();
      did_more = 1;
   endtask

   initial begin
      Worker worker;
      DerivedFinisher finisher;
      Derived derived;
      derived = new;
      worker = new;
      finisher = new;
      worker.finisher = finisher;
      worker.push();
      worker.push();
      worker.work();
      job.check();
      worker.work();
      job.check();
      did_more = 0;
      worker.push();
      worker.push();
      fork
         finish_from_task(worker);
         begin
            #1;
            did_more = 1;
         end
      join
      $stop;
   end

   final begin
      if (!did_finish) $stop;
      if (did_more) $stop;
      $display("*-* All Finished *-*");
   end
endmodule
