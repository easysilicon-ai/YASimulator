// DESCRIPTION: Verilator: Premit temporaries remain in scope after wide expansion
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [139:0] data[2][2];

  function automatic void shift(input bit row, input bit column, input logic value);
    data[row][column] = {value, data[row][column][139:1]};
  endfunction

  initial begin
    data[1][0] = {140{1'b1}};
    shift(1'b1, 1'b0, 1'b0);
    if (data[1][0] !== {1'b0, {139{1'b1}}}) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
