// -*- Verilog -*-
// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Dynamic selects with 32-bit index expressions. Exercises
// V3Unknown::isStaticlyGte with width-32 operands, where the compiler's
// '(1 << width)' computation was undefined behavior (aborts UBSan builds).
// Out-of-bounds values follow the documented Verilator behavior in
// docs/guide/languages.rst "Array Out of Bounds": power-of-2 wraps,
// non-power-of-2 returns an unspecified constant.

module t;

   logic [31:0] v32;
   logic [63:0] v64;
   int idx;
   logic bit32;
   logic bit64;
   logic [31:0] arr [0:3];
   logic [31:0] arr3 [0:2];
   logic [31:0] aval;

   initial begin
      v32 = 32'hdead_beef;
      v64 = 64'h1234_5678_9abc_def0;
      arr[0] = 10; arr[1] = 11; arr[2] = 12; arr[3] = 13;
      arr3[0] = 20; arr3[1] = 21; arr3[2] = 22;

      // ($test$plusargs keeps the index dynamic, blocking compile-time folds)
      idx = 1 + ($test$plusargs("never_defined") ? 1 : 0);

      // In-range dynamic selects return real data
      bit32 = v32[idx];  // 32'hdead_beef bit 1 is 1
      if (bit32 !== 1'b1) $stop;
      aval = arr[idx];
      if (aval !== 11) $stop;
      aval = arr3[idx];
      if (aval !== 21) $stop;

      // Out-of-bounds packed selects wrap (power-of-2 size)
      idx = 33;  // wraps to bit 1
      bit32 = v32[idx];
      if (bit32 !== 1'b1) $stop;
      idx = 65;  // wraps to bit 1 of v64, which is 0
      bit64 = v64[idx];
      if (bit64 !== 1'b0) $stop;

      // Out-of-bounds unpacked select wraps (power-of-2 size)
      idx = 5;  // wraps to element 1
      aval = arr[idx];
      if (aval !== 11) $stop;

      // Out-of-bounds unpacked select on non-power-of-2 size must not crash;
      // the result is an unspecified constant per documented behavior
      idx = 3;
      aval = arr3[idx];

      $write("*-* All Finished *-*\n");
      $finish;
   end

endmodule
