// DESCRIPTION: Verilator: Four-state conditional expressions returning real values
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
`define checkr(gotv, expv) do if ((gotv) != (expv)) begin \
  $write("%%Error: %s:%0d: got=%f exp=%f\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic condition;
  logic [31:0] unsigned_integer;
  logic signed [31:0] signed_integer;
  logic [63:0] encoded_real;
  logic [31:0] delay_value;
  logic signed [31:0] converted_integer;
  real selected;
  realtime delay_start;
  int then_calls = 0;
  int else_calls = 0;

  function automatic real counted_real(input real value, input bit is_then);
    if (is_then) then_calls++;
    else else_calls++;
    return value;
  endfunction

  initial begin
    condition = 1'bx;
    selected = condition ? counted_real(2.5, 1) : counted_real(3.5, 0);
    `checkr(selected, 0.0);
    `checkd(then_calls, 1);
    `checkd(else_calls, 1);

    selected = condition ? counted_real(4.5, 1) : counted_real(4.5, 0);
    `checkr(selected, 4.5);
    `checkd(then_calls, 2);
    `checkd(else_calls, 2);

    condition = 1'b0;
    selected = condition ? counted_real(5.5, 1) : counted_real(6.5, 0);
    `checkr(selected, 6.5);
    `checkd(then_calls, 2);
    `checkd(else_calls, 3);

    condition = 1'b1;
    selected = condition ? counted_real(7.5, 1) : counted_real(8.5, 0);
    `checkr(selected, 7.5);
    `checkd(then_calls, 3);
    `checkd(else_calls, 3);

    unsigned_integer = 7;
    selected = unsigned_integer;
    `checkr(selected, 7.0);
    `checkd(unsigned_integer < 7.5, 1);
    `checkd(unsigned_integer != 7.0, 0);
    `checkr(unsigned_integer / 2.0, 3.5);

    signed_integer = -3;
    selected = signed_integer;
    `checkr(selected, -3.0);

    encoded_real = 64'h3ff0_0000_0000_0000;
    selected = $bitstoreal(encoded_real);
    `checkr(selected, 1.0);

    unsigned_integer = 32'h0000_000x;
    selected = unsigned_integer;
    `checkr(selected, 0.0);
    `checkd(unsigned_integer < 0.5, 1);

    converted_integer = $rtoi(2.75);
    `checkd(converted_integer, 2);
    converted_integer = 2.75;
    `checkd(converted_integer, 3);

    encoded_real = 64'h3ff0_0000_0000_000x;
    selected = $bitstoreal(encoded_real);
    `checkr(selected, 1.0);

    delay_value = 5;
    delay_start = $realtime;
    #(delay_value / 2.0);
    `checkr($realtime - delay_start, 2.5);

    delay_value = 2;
    delay_start = $realtime;
    #(delay_value);
    `checkr($realtime - delay_start, 2.0);

    delay_value = 'x;
    delay_start = $realtime;
    #(delay_value);
    `checkr($realtime - delay_start, 0.0);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
