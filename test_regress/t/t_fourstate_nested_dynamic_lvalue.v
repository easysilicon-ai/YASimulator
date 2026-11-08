// DESCRIPTION: Verilator: Test four-state nested dynamic packed lvalue
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

class FourstateBuffer;
  logic [15:0] data[4];

  function void initialize();
    foreach (data[i]) begin
      for (int j = 0; j < 16; ++j) data[i][j] = 1'b1;
    end
  endfunction
endclass

module t (/*AUTOARG*/);
  logic [31:0] buffer[4];
  logic [4:0] write_pointer[4];
  bit [4:0] matrix[4][4];
  bit [7:0] octets[10];
  logic [79:0] packed_octets;
  logic [1:0] buffer_index;
  logic [1:0] row_index;
  logic [1:0] column_index;
  FourstateBuffer class_buffer;

  initial begin
    buffer = '{default: '0};
    write_pointer = '{default: '0};
    class_buffer = new;
    class_buffer.initialize();
    if (class_buffer.data[2] !== 16'hffff) $stop;

    write_pointer[3] = 5;
    buffer[3][write_pointer[3]] = 1'b1;
    if (buffer[3] !== 32'h20) $stop;

    buffer_index = 2;
    write_pointer[2] = 7;
    buffer[buffer_index][write_pointer[buffer_index]] = 1'b1;
    if (buffer[2] !== 32'h80) $stop;

    write_pointer[3] = 'x;
    buffer[3][write_pointer[3]] = 1'b0;
    if (buffer[3] !== 32'h20) $stop;

    buffer_index = 'x;
    buffer[buffer_index][0] = 1'b1;
    if (buffer[0] !== 0 || buffer[1] !== 0 || buffer[2] !== 32'h80
        || buffer[3] !== 32'h20) $stop;

    row_index = 2;
    column_index = 3;
    matrix[row_index][column_index] = 5'h1a;
    if (matrix[2][3] != 5'h1a) $stop;

    row_index = 'x;
    matrix[row_index][column_index] = 5'h0f;
    column_index = 'x;
    matrix[2][column_index] = 5'h0f;
    if (matrix[2][3] != 5'h1a) $stop;

    packed_octets = 80'h0a090807060504030201;
    for (int n = 0; n < 10; ++n) octets[n][7:0] = packed_octets[(n * 8) +: 8];
    for (int n = 0; n < 10; ++n) begin
      if (octets[n] != 8'(n + 1)) $stop;
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
