// DESCRIPTION: Verilator: Four-state task output to dynamically selected array element
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [7:0] values [0:3];
  logic [2:0] index;
  int calls;

  task automatic get_value(output logic [7:0] value);
    ++calls;
    value = 8'b10xz0101;
  endtask

  initial begin
    values = '{8'h11, 8'h22, 8'h33, 8'h44};

    index = 3'd2;
    get_value(values[index]);
    if (values[2] !== 8'b10xz0101) $stop;

    index = 3'bxxx;
    get_value(values[index]);
    index = 3'b100;
    get_value(values[index]);
    if (values[0] !== 8'h11 || values[1] !== 8'h22
        || values[2] !== 8'b10xz0101 || values[3] !== 8'h44) $stop;
    if (calls != 3) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
