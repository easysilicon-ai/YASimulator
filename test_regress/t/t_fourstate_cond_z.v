// DESCRIPTION: Verilator: Boolean conditional rewrites must preserve selected Z
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, (expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

module t;
  bit cond;
  logic data;
  wire a = cond ? 1'b1 : data;
  wire b = cond ? data : 1'b0;
  wire c = cond ? data : 1'b1;
  wire d = cond ? 1'b0 : data;
  wire e = cond ? 1'b1 : 1'bz;
  wire f = cond ? 1'bz : 1'b0;
  initial begin
    for (int state = 0; state < 4; ++state) begin
      case (state)
        0: data = 1'b0;
        1: data = 1'b1;
        2: data = 1'bx;
        3: data = 1'bz;
      endcase
      cond = 0;
      #1;
      `checkd((a !== data || b !== 1'b0 || c !== 1'b1 || d !== data
          || e !== 1'bz || f !== 1'b0), 0)
      cond = 1;
      #1;
      `checkd((a !== 1'b1 || b !== data || c !== data || d !== 1'b0
          || e !== 1'b1 || f !== 1'bz), 0)
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
