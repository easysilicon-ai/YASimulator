// DESCRIPTION: Verilator: Four-state conditional expression with class handle results
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

class item;
  int value;

  function new(input int value);
    this.value = value;
  endfunction
endclass

module t;
  logic condition;
  item first = new(1);
  item second = new(2);
  item result;

  initial begin
    condition = 1'b1;
    result = condition ? first : second;
    if (result != first) $stop;

    condition = 1'b0;
    result = condition ? first : second;
    if (result != second) $stop;

    condition = 1'bx;
    result = condition ? first : first;
    if (result != first) $stop;

    condition = 1'bz;
    result = condition ? first : second;
    if (result != null) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
