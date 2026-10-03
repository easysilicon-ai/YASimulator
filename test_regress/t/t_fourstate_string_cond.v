// DESCRIPTION: Verilator: Four-state packed string conditional
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic select;
  string text;

  task automatic check(input string expected);
    if (text != expected) begin
      $write("%%Error: got=<%s> exp=<%s>\n", text, expected);
      $stop;
    end
  endtask

  initial begin
    select = 1'b1;
    text = select ? "foo" : "bar";
    check("foo");

    select = 1'b0;
    text = select ? "foo" : "bar";
    check("bar");

    // The packed conditional is bitwise merged for an X condition, then the string conversion
    // coerces those X bits to its two-state byte representation.
    select = 1'bx;
    text = select ? "foo" : "bar";
    check("bab");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
