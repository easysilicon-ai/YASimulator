// DESCRIPTION: std::randomize only selects declared enumeration values
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

typedef enum bit [1:0] {
  A = 0,
  B = 1,
  C = 2
} enum_t;

module t;
  initial begin
    enum_t value;
    int ok;
    repeat (100) begin
      ok = std::randomize(value) with {value != A;};
      `checkd(ok, 1)
      `checkd(value == B || value == C, 1)
    end
    repeat (100) begin
      ok = std::randomize(value);
      `checkd(ok, 1)
      `checkd(value == A || value == B || value == C, 1)
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
