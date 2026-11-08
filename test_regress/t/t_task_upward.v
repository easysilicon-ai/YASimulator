// DESCRIPTION: Verilator: Verilog upward task name references
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

`timescale 1ns/1ps

module leaf #(
   parameter int VALUE = 0
   );
   task invoke_report;
      report(VALUE);
   endtask

   initial begin
      #100ps;
      invoke_report();
   end
endmodule

module parent_a #(
   parameter int BIAS = 0
   ) (output int result);
   task report(input int value);
      result = value + BIAS;
   endtask

   leaf #(.VALUE(1)) child();
endmodule

module parent_b #(
   parameter int BIAS = 0
   ) (output int result);
   task report(input int value);
      result = value + BIAS;
   endtask

   // Use the same leaf specialization under a different parent module.  The upward task target
   // must be selected from the instance scope, not cached on the shared leaf module AST.
   leaf #(.VALUE(1)) child();
endmodule

module task_holder #(
   parameter int BIAS = 0
   );
   task capture(input int value);
      int saved;
      saved = value + BIAS;
   endtask

   initial capture(33);
endmodule

module t;
   int result_a;
   int result_b;

   parent_a #(.BIAS(10)) a(result_a);
   parent_b #(.BIAS(20)) b(result_b);
   task_holder #(.BIAS(1)) holder();

   initial begin
      #200ps;
      if (result_a != 11) $stop;
      if (result_b != 21) $stop;
      if (holder.capture.saved != 34) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end
endmodule
