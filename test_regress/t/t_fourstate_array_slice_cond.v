// DESCRIPTION: Verilator: Four-state fixed-array slices and conditional expressions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [3:0] source[0:3];
  wire [3:0] sink[0:3];
  bit [3:0] then_array[0:1];
  bit [3:0] else_array[0:1];
  bit [3:0] result_array[0:1];
  logic condition;
  logic [31:0] random_value;

  assign sink[0:3] = source[0:3];

  function automatic void assign_conditional();
    // Keep the case as the first function statement. Four-state case rewriting must move both
    // statement and function-temporary insertion points from the replaced node.
    case (condition)
      1'b0: result_array = condition ? then_array : else_array;
      default: result_array = condition ? then_array : else_array;
    endcase
  endfunction

  initial begin
    source[0] = 4'b01xz;
    source[1] = 4'bz010;
    source[2] = 4'b1x01;
    source[3] = 4'b1010;
    #1;
    for (int i = 0; i < 4; ++i) begin
      if (sink[i] !== source[i]) $stop;
    end

    then_array = '{4'ha, 4'h5};
    else_array = then_array;
    condition = 1'bx;
    assign_conditional();
    if (result_array != then_array) $stop;

    else_array = '{4'h3, 4'hc};
    assign_conditional();
    if (result_array != '{default: '0}) $stop;

    random_value = $urandom_range(9, 3);
    if ($isunknown(random_value) || random_value < 3 || random_value > 9) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
