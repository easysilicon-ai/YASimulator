// DESCRIPTION: Verilator: Four-state actual for a two-state task output
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int calls;

  task automatic get_value(output bit [7:0] value);
    ++calls;
    value = 8'ha5;
  endtask

  task automatic get_wide_value(output bit [63:0] value);
    value = 64'h5a;
  endtask

  task automatic update_value(inout bit [7:0] value);
    if (value !== 8'h00) $stop;
    value = 8'h3c;
  endtask

  initial begin
    bit [31:0] data;
    bit [31:0] data_before_invalid;
    bit [7:0] array_data [0:3];
    logic [1:0] array_index;
    logic [2:0] fourstate_index;
    int index;
    logic [7:0] value;
    value = 8'hxx;
    get_value(value);
    if (value !== 8'ha5) $stop;

    data = '0;
    index = $urandom_range(3, 0);
    get_value(data[8 * index +: 8]);
    if (data[8 * index +: 8] !== 8'ha5) $stop;

    data = 32'h12345678;
    index = $urandom_range(4, 4);
    get_value(data[8 * index +: 8]);
    if (data !== 32'h12345678) $stop;
    if (calls != 3) $stop;

    index = $urandom_range(3, 0);
    get_wide_value(data[8 * index +: 8]);
    if (data[8 * index +: 8] !== 8'h5a) $stop;

    // The task body still executes when a copy-out destination has an invalid four-state
    // index, but the copy-out itself must not alias element/bit zero.
    fourstate_index = 3'd1;
    get_value(data[8 * fourstate_index +: 8]);
    if (data[15:8] !== 8'ha5) $stop;

    array_data = '{8'h11, 8'h22, 8'h33, 8'h44};
    array_index = 2'd2;
    get_value(array_data[array_index]);
    if (array_data[2] !== 8'ha5) $stop;

    data_before_invalid = data;
    fourstate_index = 3'bx;
    get_value(data[8 * fourstate_index +: 8]);
    array_index = 2'bx;
    get_value(array_data[array_index]);
    if (data !== data_before_invalid) $stop;
    if (array_data[0] !== 8'h11 || array_data[1] !== 8'h22
        || array_data[2] !== 8'ha5 || array_data[3] !== 8'h44) $stop;

    array_index = 2'bz;
    get_value(array_data[array_index]);
    if (array_data[0] !== 8'h11 || array_data[1] !== 8'h22
        || array_data[2] !== 8'ha5 || array_data[3] !== 8'h44) $stop;
    if (calls != 8) $stop;

    value = 8'hxx;
    update_value(value);
    if (value !== 8'h3c) $stop;

    array_data = '{default: 8'h00};
    array_index = 2'd1;
    update_value(array_data[array_index]);
    if (array_data[1] !== 8'h3c) $stop;

    array_index = 2'bx;
    update_value(array_data[array_index]);
    if (array_data[0] !== 8'h00 || array_data[1] !== 8'h3c
        || array_data[2] !== 8'h00 || array_data[3] !== 8'h00) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
