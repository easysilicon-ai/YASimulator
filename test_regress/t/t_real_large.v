// -*- Verilog -*-
// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Large real constants must emit through V3Number without the compiler
// casting them to int; 'static_cast<int>(9.2e12)' is undefined behavior
// (aborts UBSan builds). UVM 1.2 hits this with nanosecond-scale real
// literals.

module t;

   localparam real BIG = 9.2e12;
   localparam real SMALL = 7.0;
   real r;
   string s;

   initial begin
      // Dynamic multiplier blocks compile-time folding so the constants
      // reach the C++ emitter
      r = BIG * (1.0 + $itor($test$plusargs("never_defined")));
      s = $sformatf("%g", r);
      if (s != "9.2e+12") $stop;
      r = SMALL * 1.0;
      s = $sformatf("%g", r);
      if (s != "7") $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end

endmodule
