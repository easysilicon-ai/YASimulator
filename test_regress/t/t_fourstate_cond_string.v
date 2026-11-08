// DESCRIPTION: Verilator: Four-state conditional expression with string results
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t;
  logic condition;
  string result;
  int then_calls;
  int else_calls;

  function automatic string then_value(input string value);
    ++then_calls;
    return value;
  endfunction

  function automatic string else_value(input string value);
    ++else_calls;
    return value;
  endfunction

  function automatic logic [63:0] fourstate_value();
    return 64'd1;
  endfunction

  initial begin
    condition = 1'b1;
    result = condition ? then_value("yes") : else_value("no");
    if (result != "yes" || then_calls != 1 || else_calls != 0) $stop;

    condition = 1'b0;
    result = condition ? then_value("yes") : else_value("no");
    if (result != "no" || then_calls != 1 || else_calls != 1) $stop;

    condition = 1'bx;
    result = condition ? then_value("same") : else_value("same");
    if (result != "same" || then_calls != 2 || else_calls != 2) $stop;

    condition = 1'bz;
    result = condition ? then_value("yes") : else_value("no");
    if (result != "" || then_calls != 3 || else_calls != 3) $stop;

    condition = 1'b1;
    result = condition ? ((fourstate_value() == 1) ? $sformatf("value=%0d", 1) : "") : "";
    if (result != "value=1") $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
