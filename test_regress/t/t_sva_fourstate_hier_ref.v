// DESCRIPTION: Verilator: Four-state hierarchical-reference drivers
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module fourstate_hier_ref_child(output tri logic [1:0] value);
  assign value = t.drive_a;
  assign value = t.drive_b;
endmodule

module t;
  logic [1:0] drive_a;
  logic [1:0] drive_b;
  wire logic [1:0] observed;

  fourstate_hier_ref_child child (.value(observed));

  task automatic check(input logic [1:0] lhs, input logic [1:0] rhs,
                       input logic [1:0] expected);
    drive_a = lhs;
    drive_b = rhs;
    #1;
    if (observed !== expected) begin
      $error("hierarchical resolver: lhs=%b rhs=%b got=%b expected=%b", lhs, rhs, observed,
             expected);
    end
  endtask

  initial begin
    check(2'b0z, 2'bz1, 2'b01);
    check(2'b01, 2'b10, 2'bxx);
    check(2'bzz, 2'bzz, 2'bzz);
    check(2'bx1, 2'bz1, 2'bx1);
    check(2'b10, 2'b10, 2'b10);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
