// DESCRIPTION: Verilator: Wildcard imports from a package loaded through -I
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  import late_import_pkg::*;

  late_word_t value;
  late_import_class object;

  initial begin
    object = new;
    value = object.get_value();
    `checkd(value, 32'h1234_abcd);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
