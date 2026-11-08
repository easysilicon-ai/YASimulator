// DESCRIPTION: Verilator: Four-state wired-or net with multiple module output drivers
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module driver (
    input  logic value,
    output logic out
);
  always_comb out = value;
endmodule

module t;
  logic value_a;
  logic value_b;
  wor resolved;

  driver driver_a(value_a, resolved);
  driver driver_b(value_b, resolved);

  task automatic check(input logic a, input logic b, input logic expected);
    value_a = a;
    value_b = b;
    #1;
    if (resolved !== expected) begin
      $display("%%Error: a=%b b=%b resolved=%b expected=%b", a, b, resolved, expected);
      $stop;
    end
  endtask

  initial begin
    check(0, 0, 0);
    check(0, 1, 1);
    check(1, 0, 1);
    check(1, 1, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
