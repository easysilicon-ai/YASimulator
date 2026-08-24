// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Parsed after t_std_import_order.v, which only marked the std package
// used (via 'randomize') without importing it.  Using 'process' here
// must still trigger the real std package import.

module sub;
   initial begin
      process p;
      p = process::self();
      if (p == null) $stop;
      if (p.status() != process::RUNNING) $stop;
   end
endmodule
