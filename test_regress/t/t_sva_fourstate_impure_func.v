// DESCRIPTION: Verilator: Impure four-state function return evaluation order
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

class short_circuit_item;
  bit disabled;
endclass

class short_circuit_derived extends short_circuit_item;
endclass

class short_circuit_runner;
  function bit check(input logic [64:0] value);
    short_circuit_derived null_item;
    return (null_item == null || !null_item.disabled) && $isunknown(value);
  endfunction


  task check_after_delay(input logic [64:0] value, output bit result);
    short_circuit_derived null_item;
    #1;
    result = (null_item == null || !null_item.disabled) && $isunknown(value);
  endtask
endclass

module t;
  bit clk = 0;
  bit choose = 0;
  bit short_result;
  logic [64:0] value;
  logic [64:0] expected;
  int calls = 0;
  int x_calls = 0;
  int z_calls = 0;
  int cover_hits = 0;
  int task_hits = 0;
  short_circuit_item null_item;
  short_circuit_runner runner;

  function automatic logic [64:0] impure_value(input bit drive_z,
                                                input logic [62:0] payload);
    logic [64:0] result;
    calls++;
    if (drive_z)
      z_calls++;
    else
      x_calls++;
    result = {drive_z ? 1'bz : 1'bx, 1'b1, payload};
    return result;
  endfunction

  c_value: cover property (@(posedge clk) value === expected) cover_hits++;

  task automatic arm_impure(input bit select_x, input logic [62:0] payload,
                            input logic [64:0] expected_value);
    logic [64:0] captured;
    captured = select_x ? impure_value(0, payload) : impure_value(1, payload);
    assert property (@(posedge clk) captured === expected_value) task_hits++;
    else $error("Automatic task lost an impure four-state function result");
  endtask

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    // Function-local lifted temporaries and a detached assertion frame must retain the masks.
    arm_impure(0, 63'h135, {1'bz, 1'b1, 63'h135});
    arm_impure(1, 63'h246, {1'bx, 1'b1, 63'h246});
    `checkd(calls, 2);
    `checkd(x_calls, 1);
    `checkd(z_calls, 1);

    // Only the selected conditional arm may execute.
    value = choose ? impure_value(0, 63'h123) : impure_value(1, 63'h456);
    expected = {1'bz, 1'b1, 63'h456};
    `checkd(calls, 3);
    `checkd(x_calls, 1);
    `checkd(z_calls, 2);
    assert (value === expected);
    tick();
    `checkd(task_hits, 2);

    choose = 1;
    value = choose ? impure_value(0, 63'h789) : impure_value(1, 63'habc);
    expected = {1'bx, 1'b1, 63'h789};
    `checkd(calls, 4);
    `checkd(x_calls, 2);
    `checkd(z_calls, 2);
    assert (value === expected);
    tick();

    // A short-circuited operand must not execute the function or write its masks.
    short_result = 1'b0 && $isunknown(impure_value(0, 63'hdef));
    `checkd(short_result, 0);
    short_result = 1'b1 || $isunknown(impure_value(1, 63'h111));
    `checkd(short_result, 1);
    `checkd(calls, 4);
    `checkd(x_calls, 2);
    `checkd(z_calls, 2);
    `checkd(cover_hits, 2);

    // A two-state class member access nested in an expression with a four-state operand must
    // retain short-circuit evaluation after four-state expression lifting.
    value = 'x;
    short_result = (null_item == null || !null_item.disabled) && $isunknown(value);
    `checkd(short_result, 1);
    runner = new;
    `checkd(runner.check(value), 1);
    runner.check_after_delay(value, short_result);
    `checkd(short_result, 1);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
