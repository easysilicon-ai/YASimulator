// DESCRIPTION: Verilator: Driver pairing survives temporary array-element port connections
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

module Selected(input logic [3:0] data, output wire [3:0] o);
  for (genvar b = 0; b < 4; ++b) begin
    assign o[b] = data[b];
  end
endmodule

module t;
  logic [3:0] data;
  wire [3:0] out[3];
  for (genvar i = 0; i < 3; ++i) begin
    Selected child(data, out[i]);
  end
  initial begin
    data = 4'b0101;
    #1;
    foreach (out[i]) `checkd((out[i] !== data), 0)
    data = 4'b10xz;
    #1;
    foreach (out[i]) `checkd((out[i] !== data), 0)
    data = 4'bzzzz;
    #1;
    foreach (out[i]) `checkd((out[i] !== data), 0)
    data = 4'b1010;
    #1;
    foreach (out[i]) `checkd((out[i] !== data), 0)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
