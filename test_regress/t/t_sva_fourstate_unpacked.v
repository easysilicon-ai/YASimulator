// DESCRIPTION: Verilator: Four-state fixed unpacked-array element storage
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module unpacked_child (
    input bit clk,
    input bit check_value,
    input logic [3:0] in_values[0:1],
    output logic [3:0] out_values[0:1]
);
  int input_hits = 0;

  always_comb begin
    out_values[0] = in_values[1];
    out_values[1] = in_values[0];
  end

  c_input: cover property (@(posedge clk)
                           check_value && in_values[0] === 4'b1zx0)
    input_hits++;
endmodule

module t;
  typedef logic [3:0] nibble_array_t[0:1];

  bit clk = 0;
  int phase = 0;
  logic [1:0] read_index;
  logic [1:0] write_index;
  logic row_index;
  logic column_index;
  logic [3:0] values[0:2];
  logic [3:0] matrix[0:1][0:1];
  logic [3:0] default_matrix[0:1][0:1] = '{default: 4'h0};
  logic [3:0] uninitialized[0:1];
  logic [3:0] port_drive[0:1];
  logic [3:0] port_observed[0:1];
  nibble_array_t task_input_source;
  nibble_array_t task_output_values;
  nibble_array_t task_inout_values;
  nibble_array_t task_ref_values;
  nibble_array_t whole_lhs;
  nibble_array_t whole_rhs;
  logic [3:0] whole_matrix_lhs[0:1][0:1];
  logic [3:0] whole_matrix_rhs[0:1][0:1];
  bit port_check = 0;
  string formatted;

  int element_xz_hits = 0;
  int element_z_hits = 0;
  int multidim_hits = 0;
  int unknown_index_hits = 0;
  int known_write_hits = 0;
  int suppressed_write_hits = 0;
  int past_hits = 0;
  int uninitialized_hits = 0;
  int port_hits = 0;
  int task_input_hits = 0;
  int task_local_hits = 0;
  int task_function_hits = 0;
  int task_result_hits = 0;
  int whole_array_hits = 0;
  int multidim_invalid_hits = 0;
  int multidim_write_hits = 0;
  int multidim_write_suppressed_hits = 0;

  unpacked_child u_child (
      .clk(clk),
      .check_value(port_check),
      .in_values(port_drive),
      .out_values(port_observed)
  );

  c_element_xz: cover property (@(posedge clk)
                                phase == 1 && values[read_index] === 4'b10xz)
    element_xz_hits++;
  c_element_z: cover property (@(posedge clk)
                               phase == 2 && values[read_index] === 4'bz101)
    element_z_hits++;
  c_multidim: cover property (@(posedge clk)
                              phase == 3 && matrix[1][0] === 4'bx0z1)
    multidim_hits++;
  c_unknown_index: cover property (@(posedge clk)
                                   phase == 4 && $isunknown(values[read_index]))
    unknown_index_hits++;
  c_known_write: cover property (@(posedge clk)
                                 phase == 5 && values[2] === 4'bzx10)
    known_write_hits++;
  c_suppressed_write: cover property (@(posedge clk)
                                      phase == 6 && values[2] === 4'bzx10)
    suppressed_write_hits++;
  c_past: cover property (@(posedge clk)
                          phase == 7 && $past(values[1]) === 4'bz101
                          && values[1] === 4'bx011)
    past_hits++;
  c_uninitialized: cover property (@(posedge clk)
                                   phase == 1 && $isunknown(uninitialized[0]))
    uninitialized_hits++;
  c_port: cover property (@(posedge clk)
                          phase == 8 && port_observed[1] === 4'b1zx0
                          && port_observed[0] === 4'bx011)
    port_hits++;
  c_task_result: cover property (@(posedge clk)
      phase == 9
      && task_output_values[0] === 4'bx001
      && task_output_values[1] === 4'bz010
      && task_inout_values[0] === 4'bz011
      && task_inout_values[1] === 4'bx100
      && task_ref_values[0] === 4'bzx10
      && task_ref_values[1] === 4'b01xz)
    task_result_hits++;
  c_whole_array: cover property (@(posedge clk)
      phase == 10 && whole_lhs === whole_rhs && whole_matrix_lhs === whole_matrix_rhs)
    whole_array_hits++;
  c_multidim_invalid: cover property (@(posedge clk)
      (phase == 11 || phase == 12) && $isunknown(matrix[row_index][column_index]))
    multidim_invalid_hits++;
  c_multidim_write: cover property (@(posedge clk)
      phase == 13 && matrix[0][1] === 4'bzx01)
    multidim_write_hits++;
  c_multidim_write_suppressed: cover property (@(posedge clk)
      (phase == 14 || phase == 15) && matrix[0][1] === 4'bzx01)
    multidim_write_suppressed_hits++;
  a_sampled_array_literal: assert property (@(posedge clk)
      phase == 1 |-> default_matrix == '{'{4'h0, 4'h0}, '{4'h0, 4'h0}});

  function automatic bit array_matches(input nibble_array_t value);
    return value[0] === 4'b1zx0 && value[1] === 4'bx011;
  endfunction

  task automatic arm_task_input(input nibble_array_t value);
    assert property (@(posedge clk) value[0] === 4'b1zx0 && value[1] === 4'bx011)
      task_input_hits++;
    else
      $error("Fixed-unpacked automatic task input lost X/Z state");
  endtask

  task automatic arm_task_local(input nibble_array_t value);
    nibble_array_t local_value;
    local_value = value;
    assert property (@(posedge clk)
                     local_value[0] === 4'b1zx0 && local_value[1] === 4'bx011)
      task_local_hits++;
    else
      $error("Fixed-unpacked automatic task local lost X/Z state");
  endtask

  task automatic arm_task_function(input nibble_array_t value);
    assert property (@(posedge clk) array_matches(value))
      task_function_hits++;
    else
      $error("Fixed-unpacked automatic function input lost X/Z state");
  endtask

  task automatic drive_task_output(output nibble_array_t value);
    value[0] = 4'bx001;
    value[1] = 4'bz010;
  endtask

  task automatic update_task_inout(inout nibble_array_t value);
    value[0] = 4'bz011;
    value[1] = 4'bx100;
  endtask

  task automatic update_task_ref(ref nibble_array_t value);
    value[0] = 4'bzx10;
    value[1] = 4'b01xz;
  endtask

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    assert (default_matrix[0][0] === 4'h0);
    assert (default_matrix[0][1] === 4'h0);
    assert (default_matrix[1][0] === 4'h0);
    assert (default_matrix[1][1] === 4'h0);
    assert (default_matrix == '{'{4'h0, 4'h0}, '{4'h0, 4'h0}});
    values[0] = 4'b10xz;
    values[1] = 4'bz101;
    values[2] = 4'b0101;
    matrix[0][0] = 4'b0000;
    matrix[0][1] = 4'b0000;
    matrix[1][0] = 4'bx0z1;
    matrix[1][1] = 4'b0000;

    read_index = 0;
    phase = 1;
    tick();

    read_index = 1;
    phase = 2;
    tick();

    phase = 3;
    tick();

    read_index = 2'bx;
    phase = 4;
    tick();

    write_index = 2;
    values[write_index] = 4'bzx10;
    phase = 5;
    tick();

    write_index = 2'bx;
    values[write_index] = 4'b1111;
    phase = 6;
    tick();

    values[1] = 4'bx011;
    phase = 7;
    tick();

    port_drive[0] = 4'b1zx0;
    port_drive[1] = 4'bx011;
    port_check = 1;
    phase = 8;
    tick();

    task_input_source[0] = 4'b1zx0;
    task_input_source[1] = 4'bx011;
    arm_task_input(task_input_source);
    arm_task_local(task_input_source);
    arm_task_function(task_input_source);
    drive_task_output(task_output_values);
    task_inout_values[0] = 4'b0000;
    task_inout_values[1] = 4'b0000;
    update_task_inout(task_inout_values);
    task_ref_values[0] = 4'b0000;
    task_ref_values[1] = 4'b0000;
    update_task_ref(task_ref_values);
    port_check = 0;
    phase = 9;
    tick();

    whole_lhs[0] = 4'b10xz;
    whole_lhs[1] = 4'bz101;
    whole_rhs = whole_lhs;
    whole_matrix_lhs = '{'{4'bx001, 4'bz010}, '{4'b01xz, 4'b1zx0}};
    whole_matrix_rhs = whole_matrix_lhs;
    assert (whole_lhs === whole_rhs);
    assert (!(whole_lhs !== whole_rhs));
    assert (whole_matrix_lhs === whole_matrix_rhs);
    assert (whole_matrix_lhs === '{'{4'bx001, 4'bz010}, '{4'b01xz, 4'b1zx0}});
    assert ((whole_lhs == whole_rhs) === 1'bx);
    assert ((whole_lhs != whole_rhs) === 1'bx);
    assert ((whole_matrix_lhs == whole_matrix_rhs) === 1'bx);
    assert ((whole_matrix_lhs == '{'{4'bx001, 4'bz010}, '{4'b01xz, 4'b1zx0}}) === 1'bx);
    phase = 10;
    tick();

    row_index = 1'bx;
    column_index = 0;
    phase = 11;
    tick();
    row_index = 1;
    column_index = 1'bx;
    phase = 12;
    tick();

    row_index = 0;
    column_index = 1;
    matrix[row_index][column_index] = 4'bzx01;
    phase = 13;
    tick();
    row_index = 1'bx;
    column_index = 1;
    matrix[row_index][column_index] = 4'b1111;
    phase = 14;
    tick();
    row_index = 0;
    column_index = 1'bx;
    matrix[row_index][column_index] = 4'b1111;
    phase = 15;
    tick();

    whole_rhs[1] = 4'bx101;
    assert (whole_lhs !== whole_rhs);
    assert (!(whole_lhs === whole_rhs));
    assert ((whole_lhs == whole_rhs) === 1'bx);
    assert ((whole_lhs != whole_rhs) === 1'bx);
    whole_rhs[0] = 4'b00xz;
    assert ((whole_lhs == whole_rhs) === 1'b0);
    assert ((whole_lhs != whole_rhs) === 1'b1);
    whole_rhs = whole_lhs;
    whole_matrix_rhs[1][0] = 4'b01z1;
    assert (whole_matrix_lhs !== whole_matrix_rhs);

    `checkd(element_xz_hits, 1);
    `checkd(element_z_hits, 1);
    `checkd(multidim_hits, 1);
    `checkd(unknown_index_hits, 1);
    `checkd(known_write_hits, 1);
    `checkd(suppressed_write_hits, 1);
    `checkd(past_hits, 1);
    `checkd(uninitialized_hits, 1);
    `checkd(port_hits, 1);
    `checkd(u_child.input_hits, 1);
    `checkd(task_input_hits, 1);
    `checkd(task_local_hits, 1);
    `checkd(task_function_hits, 1);
    `checkd(task_result_hits, 1);
    `checkd(whole_array_hits, 1);
    `checkd(multidim_invalid_hits, 2);
    `checkd(multidim_write_hits, 1);
    `checkd(multidim_write_suppressed_hits, 2);
    values[0] = 4'bxxxx;
    values[1] = 4'bzzzz;
    values[2] = 4'h5;
    formatted = $sformatf("%p", values);
    if (formatted != "'{'hx, 'hz, 'h5}") begin
      $write("fixed array format: got=%s\n", formatted);
      $stop;
    end
    matrix = '{'{4'h1, 4'h2}, '{4'hx, 4'hz}};
    formatted = $sformatf("%p", matrix);
    if (formatted != "'{'{'h1, 'h2}, '{'hx, 'hz}}") begin
      $write("nested fixed array format: got=%s\n", formatted);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
