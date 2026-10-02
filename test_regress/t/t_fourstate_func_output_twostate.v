// DESCRIPTION: Verilator: Four-state actual for a two-state function output/inout
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int calls;

  function automatic logic [7:0] get_value(output bit [7:0] value);
    ++calls;
    value = 8'ha5;
    get_value = 8'hx5;
  endfunction

  function automatic logic [7:0] update_value(inout bit [7:0] value);
    ++calls;
    if (value !== 8'h00) $stop;
    value = 8'h3c;
    update_value = 8'hz7;
  endfunction

  initial begin
    bit [7:0] array_data [0:3];
    logic [1:0] array_index;
    logic [7:0] result;
    logic [7:0] value;

    value = 8'hxx;
    result = get_value(value);
    if (value !== 8'ha5 || result !== 8'hx5) $stop;

    array_data = '{8'h11, 8'h22, 8'h33, 8'h44};
    array_index = 2'd2;
    result = get_value(array_data[array_index]);
    if (array_data[2] !== 8'ha5 || result !== 8'hx5) $stop;

    // The function body and return value remain observable for an invalid output location,
    // while copy-out must not alias an array element.
    array_index = 2'bx;
    result = get_value(array_data[array_index]);
    if (result !== 8'hx5) $stop;
    if (array_data[0] !== 8'h11 || array_data[1] !== 8'h22
        || array_data[2] !== 8'ha5 || array_data[3] !== 8'h44) $stop;

    value = 8'hxx;
    result = update_value(value);
    if (value !== 8'h3c || result !== 8'hz7) $stop;

    array_data = '{default: 8'h00};
    array_index = 2'd1;
    result = update_value(array_data[array_index]);
    if (array_data[1] !== 8'h3c || result !== 8'hz7) $stop;

    array_index = 2'bz;
    result = update_value(array_data[array_index]);
    if (result !== 8'hz7) $stop;
    if (array_data[0] !== 8'h00 || array_data[1] !== 8'h3c
        || array_data[2] !== 8'h00 || array_data[3] !== 8'h00) $stop;
    if (calls != 6) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
