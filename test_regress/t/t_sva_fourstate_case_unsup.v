// DESCRIPTION: Verilator: Four-state procedural case item single-evaluation semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [3:0] selector;
  int result3;
  int result4;
  int side_effects = 0;
  int fourstate_side_effects = 0;

  function automatic bit [3:0] impure_item(input bit [3:0] value);
    side_effects++;
    return value;
  endfunction

  function automatic logic [3:0] impure_fourstate_item(input logic [3:0] value);
    fourstate_side_effects++;
    return value;
  endfunction

  initial begin
    selector = 4'b0010;
    case (selector)
      impure_item(4'b0001): result4 = 1;
      impure_item(4'b0010): result4 = 2;
      impure_item(4'b0011): result4 = 3;
      default: result4 = 0;
    endcase
    assert (result4 == 2);
    assert (side_effects == 2);

    // Once an earlier item matches, later impure item expressions remain unevaluated.
    case (selector)
      4'b0010: result3 = 10;
      impure_item(4'b0010): result3 = 11;
      default: result3 = 12;
    endcase
    assert (result3 == 10);
    assert (side_effects == 2);

    // A four-state function result carries its value and X/Z masks through one shared call.
    selector = 4'bx001;
    case (selector)
      (impure_fourstate_item(4'bx001) ^ 4'b0000): result4 = 20;
      default: result4 = 21;
    endcase
    assert (result4 == 20);
    assert (fourstate_side_effects == 1);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
