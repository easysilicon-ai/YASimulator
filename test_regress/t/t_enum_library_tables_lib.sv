// DESCRIPTION: Verilator: Shared enum lookup tables across library specializations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

package enum_library;
  class Tables #(
      type T = int,
      int WIDTH = 3,
      bit [WIDTH-1:0] LAST = 5
  );
    typedef enum bit [WIDTH-1:0] {ZERO = 0, ONE = 1, FINAL = LAST} E;
    E value;

    function void check(int step);
      bit [WIDTH-1:0] raw;
      raw = step % 3 == 2 ? LAST : WIDTH'(step % 3);
      `checkh($cast(value, raw), 1);
      case (step % 3)
        0: begin
          `checkh(value.name(), "ZERO");
          `checkh(value.next(), ONE);
          `checkh(value.prev(), FINAL);
        end
        1: begin
          `checkh(value.name(), "ONE");
          `checkh(value.next(), FINAL);
          `checkh(value.prev(), ZERO);
        end
        2: begin
          `checkh(value.name(), "FINAL");
          `checkh(value.next(), ZERO);
          `checkh(value.prev(), ONE);
        end
      endcase
      // A rejected cast preserves the previous enum value.
      `checkh($cast(value, WIDTH'(2)), 0);
      `checkh(value, raw);
    endfunction
  endclass
endpackage

`undef stop
`undef checkh
