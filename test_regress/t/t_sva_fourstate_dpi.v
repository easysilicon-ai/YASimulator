// DESCRIPTION: Verilator: Four-state DPI packed-vector transport
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  typedef struct packed {
    logic [2:0] kind;
    logic [3:0] payload;
  } packed_s;
  typedef union packed {
    logic [6:0] raw;
    packed_s fields;
  } packed_u;

  import "DPI-C" context function void dpi_fourstate_mutate(
      input logic [6:0] input7,
      input logic [64:0] input65,
      input logic input1,
      input logic [6:0] input_array [0:1],
      output logic [6:0] output7,
      output logic [64:0] output65,
      output logic output1,
      output logic [6:0] output_array [0:1],
      inout logic [6:0] inout7,
      inout logic [64:0] inout65,
      inout logic inout1,
      inout logic [6:0] inout_array [0:1],
      input packed_s input_struct,
      output packed_s output_struct,
      inout packed_u inout_union,
      input logic [2:0] input_matrix [0:1][0:1],
      output logic [2:0] output_matrix [0:1][0:1],
      inout logic [2:0] inout_matrix [0:1][0:1]
  );
  import "DPI-C" function logic dpi_fourstate_return(input bit return_z);

  function void dpi_fourstate_export(
      input logic [6:0] export_input7,
      input logic export_input1,
      input logic [6:0] export_input_array [0:1],
      output logic [6:0] export_output7,
      output logic export_output1,
      output logic [6:0] export_output_array [0:1],
      inout logic [64:0] export_inout65,
      input packed_s export_input_struct,
      output packed_s export_output_struct,
      inout packed_u export_inout_union,
      input logic [2:0] export_input_matrix [0:1][0:1],
      output logic [2:0] export_output_matrix [0:1][0:1],
      inout logic [2:0] export_inout_matrix [0:1][0:1]
  );
    assert (export_input7 === 7'b10xz_101);
    assert (export_input1 === 1'bz);
    assert (export_input_array[0] === 7'b10xz_101);
    assert (export_input_array[1] === 7'bz01x_010);
    assert ($countbits(export_inout65, 'x) == 16);
    assert ($countbits(export_inout65, 'z) == 16);
    assert (export_input_struct === packed_s'(7'b10xz_101));
    assert (export_inout_union.raw === 7'bz01x_010);
    assert (export_input_matrix[0][0] === 3'b0x1);
    assert (export_input_matrix[0][1] === 3'bz10);
    assert (export_input_matrix[1][0] === 3'b1z0);
    assert (export_input_matrix[1][1] === 3'bx01);
    assert (export_inout_matrix === export_input_matrix);
    export_output7 = 7'bzx10_zx1;
    export_output1 = 1'bx;
    export_output_array[0] = 7'bx10z_x10;
    export_output_array[1] = 7'b10zx_10z;
    export_inout65 = 'z;
    export_output_struct = packed_s'(7'bx10z_x10);
    export_inout_union.raw = 7'bzx10_zx1;
    export_output_matrix[0][0] = 3'bx10;
    export_output_matrix[0][1] = 3'b10z;
    export_output_matrix[1][0] = 3'b0zx;
    export_output_matrix[1][1] = 3'bzx1;
    export_inout_matrix = export_output_matrix;
  endfunction
  export "DPI-C" function dpi_fourstate_export;

  function logic dpi_fourstate_export_return(input bit return_z);
    return return_z ? 1'bz : 1'bx;
  endfunction
  export "DPI-C" function dpi_fourstate_export_return;

  logic [6:0] input7;
  logic [64:0] input65;
  logic input1;
  logic [6:0] input_array [0:1];
  logic [6:0] output7;
  logic [64:0] output65;
  logic output1;
  logic [6:0] output_array [0:1];
  logic [6:0] inout7;
  logic [64:0] inout65;
  logic inout1;
  logic [6:0] inout_array [0:1];
  logic [6:0] expected7;
  logic [64:0] expected65;
  logic [6:0] expected_array [0:1];
  packed_s input_struct;
  packed_s output_struct;
  packed_u inout_union;
  logic [2:0] input_matrix [0:1][0:1];
  logic [2:0] output_matrix [0:1][0:1];
  logic [2:0] inout_matrix [0:1][0:1];
  logic [2:0] expected_matrix [0:1][0:1];

  initial begin
    input7 = 7'b10xz_101;
    input1 = 1'bx;
    input_array[0] = input7;
    input_array[1] = 7'bz01x_010;
    input65 = '0;
    input65[0] = 1'b1;
    input65[31] = 1'bx;
    input65[32] = 1'bz;
    input65[63] = 1'bx;
    input65[64] = 1'bz;
    inout7 = input7;
    inout65 = input65;
    inout1 = 1'bz;
    inout_array = input_array;

    expected7 = 7'bzx10_zx1;
    expected65 = '0;
    for (int i = 0; i < 65; ++i) begin
      case (i % 4)
        0: expected65[i] = 1'b0;
        1: expected65[i] = 1'b1;
        2: expected65[i] = 1'bx;
        3: expected65[i] = 1'bz;
      endcase
    end
    expected_array[0] = 7'bx10z_x10;
    expected_array[1] = 7'b10zx_10z;
    input_struct = packed_s'(7'b10xz_101);
    inout_union.raw = 7'bz01x_010;
    input_matrix[0][0] = 3'b0x1;
    input_matrix[0][1] = 3'bz10;
    input_matrix[1][0] = 3'b1z0;
    input_matrix[1][1] = 3'bx01;
    inout_matrix = input_matrix;
    expected_matrix[0][0] = 3'bx10;
    expected_matrix[0][1] = 3'b10z;
    expected_matrix[1][0] = 3'b0zx;
    expected_matrix[1][1] = 3'bzx1;

    assert (dpi_fourstate_return(1'b0) === 1'bx);
    assert (dpi_fourstate_return(1'b1) === 1'bz);

    dpi_fourstate_mutate(input7, input65, input1, input_array, output7, output65, output1,
                         output_array, inout7, inout65, inout1, inout_array, input_struct,
                         output_struct, inout_union, input_matrix, output_matrix, inout_matrix);

    assert (output7 === expected7);
    assert (inout7 === expected7);
    assert (output65 === expected65);
    assert (inout65 === expected65);
    assert (output1 === 1'bz);
    assert (inout1 === 1'bx);
    assert (output_array[0] === expected_array[0]);
    assert (output_array[1] === expected_array[1]);
    assert (inout_array[0] === expected_array[0]);
    assert (inout_array[1] === expected_array[1]);
    assert (output_array === expected_array);
    assert (inout_array === expected_array);
    assert (output_struct === packed_s'(7'bx10z_x10));
    assert (inout_union.raw === 7'bzx10_zx1);
    assert (output_matrix === expected_matrix);
    assert (inout_matrix === expected_matrix);
    assert ($isunknown(output7));
    assert ($isunknown(output65));
    assert ($countbits(output65, 'x) == 16);
    assert ($countbits(output65, 'z) == 16);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
