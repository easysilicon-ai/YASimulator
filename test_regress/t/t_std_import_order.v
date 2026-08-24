// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// This file must be parsed BEFORE t_std_import_order2.v (see the .py).
// Lexing the 'randomize' keyword marks the std package as used without
// importing it; the second file then needs a real std import for
// 'process'.

class Cls;
   rand int x;
   constraint c { x inside {[0:10]}; }
endclass

module t;
   sub sub();
   initial begin
      Cls c;
      c = new;
      if (c.randomize() != 1) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end
endmodule
