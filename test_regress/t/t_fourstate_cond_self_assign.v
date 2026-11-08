// DESCRIPTION: Verilator: Four-state conditional self-assignment elimination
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

class selector;
  function automatic logic [30:0] select_or_keep(
      input logic [30:0] value, input logic select, input logic [30:0] xor_mask);
    value = select ? (value ^ xor_mask) : value;
    return value;
  endfunction
endclass

module t;
  logic condition;
  logic [30:0] input_value = 31'h1234567;
  logic [30:0] mask = 31'h15555555;
  logic [30:0] result;
  logic [30:0] expected;
  selector selector_h = new();

  initial begin
    condition = 1'b0;
    result = selector_h.select_or_keep(input_value, condition, mask);
    `checkd(result === input_value, 1)

    condition = 1'b1;
    result = selector_h.select_or_keep(input_value, condition, mask);
    `checkd(result === (input_value ^ mask), 1)

    expected = input_value;
    for (int bit_index = 0; bit_index < 31; ++bit_index) begin
      if (mask[bit_index]) expected[bit_index] = 1'bx;
    end
    condition = 1'bx;
    result = selector_h.select_or_keep(input_value, condition, mask);
    `checkd(result === expected, 1)

    condition = 1'bz;
    result = selector_h.select_or_keep(input_value, condition, mask);
    `checkd(result === expected, 1)

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
