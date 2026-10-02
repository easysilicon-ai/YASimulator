// DESCRIPTION: Verilator: Dynamic four-state SVA truth and implication semantics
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

module t;
  typedef struct packed {
    logic [1:0] head;
    logic [1:0] tail;
  } packed_s;
  typedef union packed {
    logic [3:0] raw;
    packed_s fields;
  } packed_u;

  bit clk = 0;
  logic data = 1'bx;
  logic [3:0] source;
  logic [3:0] copied;
  logic [3:0] composed;
  logic [3:0] selected;
  logic [3:0] merged;
  logic [3:0] bitwise;
  logic [3:0] vector_selected;
  bit choose;
  logic choose4;
  logic logic_x;
  logic [3:0] vector_condition;
  logic [3:0] arithmetic_known;
  logic [3:0] arithmetic_unknown;
  logic [7:0] power_base_unsigned;
  logic signed [7:0] power_base_signed;
  logic [2:0] power_exponent_unsigned;
  logic signed [2:0] power_exponent_signed;
  logic [7:0] power_unknown_base;
  logic [2:0] power_unknown_exponent;
  logic [7:0] power_uu;
  logic [7:0] power_us;
  logic signed [7:0] power_su;
  logic signed [7:0] power_ss;
  logic [7:0] power_unknown_base_result;
  logic [7:0] power_unknown_exponent_result;
  logic [1:0] shift_unknown;
  logic signed [3:0] shift_signed_z;
  logic signed [3:0] shifted_signed_z;
  logic [3:0] inside_unknown;
  logic [3:0] task_output_x;
  logic [3:0] task_output_z;
  logic [3:0] task_inout_value;
  logic [3:0] task_ref_value;
  bit [6:0] task_twostate_output;
  bit [6:0] task_twostate_inout;
  bit [6:0] function_twostate_output;
  bit [6:0] function_twostate_inout;
  logic [3:0] function_writable_result;
  logic reduce_or_unknown;
  logic reduce_or_known;
  logic reduce_and_unknown;
  logic reduce_and_known;
  logic reduce_xor_unknown;
  logic [1:0] replicate_source;
  logic [3:0] replicated_unknown;
  logic [3:0] replicated_known;
  logic [3:0] index_source;
  logic [1:0] index_unknown;
  logic [1:0] index_known;
  logic selected_unknown_index;
  logic selected_known_index;
  logic [3:0] partial_written;
  bit [1:0] partial_index;
  logic [3:0] dynamic_partial_written;
  logic [1:0] partial_logic_index;
  packed_s packed_value;
  packed_u packed_union;
  logic [1:0][1:0] packed_array;
  logic capture_start;
  logic [3:0] capture_value;
  bit capture_expect_unknown;
  int truth_passes = 0;
  int truth_failures = 0;
  int unknown_hits = 0;
  int case_x_hits = 0;
  int case_z_hits = 0;
  int logical_x_failures = 0;
  int antecedent_failures = 0;
  int consequent_passes = 0;
  int consequent_failures = 0;
  int truth_cover_hits = 0;
  int disable_failures = 0;
  int copy_hits = 0;
  int concat_hits = 0;
  int select_false_hits = 0;
  int select_true_hits = 0;
  int merge_hits = 0;
  int bitwise_hits = 0;
  int literal_unknown_hits = 0;
  int bitwise_unknown_hits = 0;
  int logical_z_failures = 0;
  int logand_false_failures = 0;
  int logor_true_passes = 0;
  int lognot_unknown_hits = 0;
  int logand_unknown_hits = 0;
  int logor_unknown_hits = 0;
  int vector_select_hits = 0;
  int arithmetic_known_hits = 0;
  int arithmetic_unknown_hits = 0;
  int power_known_hits = 0;
  int power_unknown_hits = 0;
  int relational_known_hits = 0;
  int relational_unknown_hits = 0;
  int shift_known_hits = 0;
  int shift_unknown_hits = 0;
  int shift_left_z_hits = 0;
  int shift_right_z_hits = 0;
  int shift_signed_z_hits = 0;
  int inside_wild_hits = 0;
  int inside_unknown_hits = 0;
  int inside_mismatch_failures = 0;
  int wildeq_wild_hits = 0;
  int wildeq_unknown_hits = 0;
  int wildneq_true_hits = 0;
  int auto_capture_hits = 0;
  int task_capture_hits = 0;
  int task_case_hits = 0;
  int task_local_hits = 0;
  int function_capture_hits = 0;
  int task_output_x_hits = 0;
  int task_output_z_hits = 0;
  int task_inout_hits = 0;
  int task_ref_hits = 0;
  int function_const_ref_hits = 0;
  int function_return_x_hits = 0;
  int function_return_z_hits = 0;
  int function_return_pair_hits = 0;
  int function_return_nested_hits = 0;
  int function_return_dynamic_hits = 0;
  int function_return_task_hits = 0;
  int function_return_noarg_hits = 0;
  int reduce_or_unknown_hits = 0;
  int reduce_or_known_hits = 0;
  int reduce_and_unknown_hits = 0;
  int reduce_and_known_hits = 0;
  int reduce_xor_unknown_hits = 0;
  int replicate_unknown_hits = 0;
  int replicate_known_hits = 0;
  int unknown_index_hits = 0;
  int known_index_hits = 0;
  int partial_write_hits = 0;
  int dynamic_partial_write_hits = 0;
  int packed_value_hits = 0;
  int packed_member_hits = 0;
  int packed_union_hits = 0;
  int packed_array_hits = 0;
  int packed_task_hits = 0;
  int packed_function_hits = 0;

  property p_auto_capture;
    logic [3:0] saved;
    bit expect_unknown;
    (capture_start, saved = capture_value, expect_unknown = capture_expect_unknown)
        ##1 ($isunknown(saved) == expect_unknown);
  endproperty

  a_truth: assert property (@(posedge clk) data) truth_passes++;
  else truth_failures++;
  c_unknown: cover property (@(posedge clk) $isunknown(data)) unknown_hits++;
  c_case_x: cover property (@(posedge clk) data === 1'bx) case_x_hits++;
  c_case_z: cover property (@(posedge clk) data === 1'bz) case_z_hits++;
  a_logical_x: assert property (@(posedge clk) data == 1'bx)
    $error("Logical equality against X unexpectedly passed");
  else logical_x_failures++;
  a_antecedent: assert property (@(posedge clk) data |-> 1'b0)
    ;
  else antecedent_failures++;
  a_consequent: assert property (@(posedge clk) 1'b1 |-> data) consequent_passes++;
  else consequent_failures++;
  c_truth: cover property (@(posedge clk) data) truth_cover_hits++;
  a_disable: assert property (@(posedge clk) disable iff (data) 1'b0)
    $error("False property unexpectedly passed");
  else disable_failures++;
  c_copy: cover property (@(posedge clk) copied === 4'b1zx0) copy_hits++;
  c_concat: cover property (@(posedge clk) composed === 4'bx0z1) concat_hits++;
  c_select_false: cover property (@(posedge clk) selected === 4'b10xz)
    select_false_hits++;
  c_select_true: cover property (@(posedge clk) selected === 4'bz101) select_true_hits++;
  c_merge: cover property (@(posedge clk) merged === 4'bz1x1) merge_hits++;
  c_bitwise: cover property (@(posedge clk) bitwise === 4'b0x00) bitwise_hits++;
  c_literal_unknown: cover property (@(posedge clk) $isunknown({2'bz1, source[1:0]}))
    literal_unknown_hits++;
  c_bitwise_unknown: cover property (@(posedge clk) $isunknown(4'b1zx0 & 4'b0101))
    bitwise_unknown_hits++;
  a_logical_z: assert property (@(posedge clk) source == 4'b1zx0)
    $error("Logical equality against X/Z unexpectedly passed");
  else logical_z_failures++;
  a_logand_false: assert property (@(posedge clk) logic_x && 1'b0)
    $error("X && 0 unexpectedly passed");
  else logand_false_failures++;
  a_logor_true: assert property (@(posedge clk) logic_x || 1'b1) logor_true_passes++;
  else $error("X || 1 unexpectedly failed");
  c_lognot_unknown: cover property (@(posedge clk) $isunknown(!logic_x))
    lognot_unknown_hits++;
  c_logand_unknown: cover property (@(posedge clk) $isunknown(logic_x && 1'b1))
    logand_unknown_hits++;
  c_logor_unknown: cover property (@(posedge clk) $isunknown(logic_x || 1'b0))
    logor_unknown_hits++;
  c_vector_select: cover property (@(posedge clk) vector_selected === 4'bz101)
    vector_select_hits++;
  c_arithmetic_known: cover property (@(posedge clk) (arithmetic_known + 4'd1) === 4'd4)
    arithmetic_known_hits++;
  c_arithmetic_unknown: cover property (@(posedge clk)
                                        $isunknown(arithmetic_unknown + 4'd1))
    arithmetic_unknown_hits++;
  c_power_known: cover property (@(posedge clk)
      power_uu === 8'd27 && power_us === 8'd27
      && power_su === -8'sd8 && power_ss === -8'sd8)
    power_known_hits++;
  c_power_unknown: cover property (@(posedge clk)
      $isunknown(power_unknown_base_result)
      && $isunknown(power_unknown_exponent_result))
    power_unknown_hits++;
  c_relational_known: cover property (@(posedge clk) arithmetic_known < 4'd4)
    relational_known_hits++;
  c_relational_unknown: cover property (@(posedge clk)
                                        $isunknown(arithmetic_unknown < 4'd4))
    relational_unknown_hits++;
  c_shift_known: cover property (@(posedge clk) (arithmetic_known << 1) === 4'd6)
    shift_known_hits++;
  c_shift_unknown: cover property (@(posedge clk)
                                   $isunknown(arithmetic_known << shift_unknown))
    shift_unknown_hits++;
  c_shift_left_z: cover property (@(posedge clk) (source << 1) === 4'bzx00)
    shift_left_z_hits++;
  c_shift_right_z: cover property (@(posedge clk) (source >> 1) === 4'b01zx)
    shift_right_z_hits++;
  c_shift_signed_z: cover property (@(posedge clk) shifted_signed_z === 4'bzz10)
    shift_signed_z_hits++;
  c_inside_wild: cover property (@(posedge clk) inside_unknown inside {4'b?001})
    inside_wild_hits++;
  c_inside_unknown: cover property (@(posedge clk)
                                    $isunknown(inside_unknown inside {4'b0001}))
    inside_unknown_hits++;
  a_inside_mismatch: assert property (@(posedge clk) inside_unknown inside {4'b?010})
    $error("inside unexpectedly ignored a known mismatch");
  else inside_mismatch_failures++;
  c_wildeq_wild: cover property (@(posedge clk) inside_unknown ==? 4'b?001)
    wildeq_wild_hits++;
  c_wildeq_unknown: cover property (@(posedge clk)
                                    $isunknown(inside_unknown ==? 4'b0001))
    wildeq_unknown_hits++;
  c_wildneq_true: cover property (@(posedge clk) inside_unknown !=? 4'b?010)
    wildneq_true_hits++;
  c_auto_capture: cover property (@(posedge clk) p_auto_capture) auto_capture_hits++;
  c_task_output_x: cover property (@(posedge clk) task_output_x === 4'bx001)
    task_output_x_hits++;
  c_task_output_z: cover property (@(posedge clk) task_output_z === 4'bz010)
    task_output_z_hits++;
  c_task_inout: cover property (@(posedge clk) task_inout_value === 4'bz011)
    task_inout_hits++;
  c_task_ref: cover property (@(posedge clk) task_ref_value === 4'bzx10)
    task_ref_hits++;
  // The const-ref function is read-only, but Verilator conservatively warns about cloning any
  // expression containing a ref argument.  Keep the exact sampled-value behavior under test.
  /* verilator lint_off SIDEEFFECT */
  c_function_const_ref: cover property (@(posedge clk) value_is_unknown_const_ref(source))
    function_const_ref_hits++;
  /* verilator lint_on SIDEEFFECT */
  c_function_return_x: cover property (@(posedge clk)
                                       make_fourstate(0, 3'b001) === 4'bx001)
    function_return_x_hits++;
  c_function_return_z: cover property (@(posedge clk)
                                       make_fourstate(1, 3'b010) === 4'bz010)
    function_return_z_hits++;
  c_function_return_pair: cover property (@(posedge clk)
      make_fourstate(0, 3'b011) === 4'bx011
      && make_fourstate(1, 3'b100) === 4'bz100)
    function_return_pair_hits++;
  c_function_return_nested: cover property (@(posedge clk)
                                             wrap_fourstate(1) === 4'bz110)
    function_return_nested_hits++;
  c_function_return_dynamic: cover property (@(posedge clk)
                                              identity_fourstate(source) === 4'b1zx0)
    function_return_dynamic_hits++;
  c_function_return_noarg: cover property (@(posedge clk)
                                            constant_fourstate() === 4'bxz01)
    function_return_noarg_hits++;
  c_reduce_or_unknown: cover property (@(posedge clk) $isunknown(reduce_or_unknown))
    reduce_or_unknown_hits++;
  c_reduce_or_known: cover property (@(posedge clk)
                                    !$isunknown(reduce_or_known) && reduce_or_known)
    reduce_or_known_hits++;
  c_reduce_and_unknown: cover property (@(posedge clk) $isunknown(reduce_and_unknown))
    reduce_and_unknown_hits++;
  c_reduce_and_known: cover property (@(posedge clk)
                                     !$isunknown(reduce_and_known) && !reduce_and_known)
    reduce_and_known_hits++;
  c_reduce_xor_unknown: cover property (@(posedge clk) $isunknown(reduce_xor_unknown))
    reduce_xor_unknown_hits++;
  c_replicate_unknown: cover property (@(posedge clk) replicated_unknown === 4'bx1x1)
    replicate_unknown_hits++;
  c_replicate_known: cover property (@(posedge clk)
                                     !$isunknown(replicated_known)
                                     && replicated_known == 4'b0101)
    replicate_known_hits++;
  c_unknown_index: cover property (@(posedge clk) $isunknown(selected_unknown_index))
    unknown_index_hits++;
  c_known_index: cover property (@(posedge clk)
                                 !$isunknown(selected_known_index) && selected_known_index)
    known_index_hits++;
  c_partial_write: cover property (@(posedge clk) partial_written === 4'bzxz1)
    partial_write_hits++;
  c_dynamic_partial_write: cover property (@(posedge clk)
                                            dynamic_partial_written === 4'b00x0)
    dynamic_partial_write_hits++;
  c_packed_value: cover property (@(posedge clk) packed_value === 4'bxzz0)
    packed_value_hits++;
  c_packed_member: cover property (@(posedge clk)
                                   $isunknown(packed_value.head)
                                   && packed_value.tail === 2'bz0)
    packed_member_hits++;
  c_packed_union: cover property (@(posedge clk)
                                  packed_union.raw === 4'bz10x
                                  && packed_union.fields.head === 2'bz1)
    packed_union_hits++;
  c_packed_array: cover property (@(posedge clk)
                                  packed_array[1] === 2'bxz
                                  && packed_array[0] === 2'b00)
    packed_array_hits++;
  c_packed_function: cover property (@(posedge clk)
                                     identity_packed(packed_value) === 4'bxzz0)
    packed_function_hits++;

  task automatic arm_task_capture(input logic [3:0] value, input bit expect_unknown);
    assert property (@(posedge clk) $isunknown(value) == expect_unknown)
      task_capture_hits++;
    else
      $error("Automatic task formal lost four-state value");
  endtask

  task automatic arm_task_case(input logic [3:0] value,
                               input logic [3:0] expected);
    assert property (@(posedge clk) value === expected)
      task_case_hits++;
    else
      $error("Automatic task formal lost exact X/Z value");
  endtask

  task automatic arm_task_local(input logic [3:0] value, input bit expect_unknown);
    logic [3:0] local_value;
    local_value = value;
    assert property (@(posedge clk) $isunknown(local_value) == expect_unknown)
      task_local_hits++;
    else
      $error("Automatic task local lost four-state value");
  endtask

  function automatic bit value_is_unknown(input logic [3:0] value);
    return $isunknown(value);
  endfunction

  function automatic bit value_is_unknown_const_ref(const ref logic [3:0] value);
    return $isunknown(value);
  endfunction

  function automatic logic [3:0] make_fourstate(input bit drive_z,
                                                 input logic [2:0] payload);
    return drive_z ? {1'bz, payload} : {1'bx, payload};
  endfunction

  function automatic logic [3:0] wrap_fourstate(input bit drive_z);
    return make_fourstate(drive_z, drive_z ? 3'b110 : 3'b101);
  endfunction

  function automatic logic [3:0] identity_fourstate(input logic [3:0] value);
    return value;
  endfunction

  function automatic logic [3:0] constant_fourstate();
    return 4'bxz01;
  endfunction

  function automatic packed_s identity_packed(input packed_s value);
    return value;
  endfunction

  task automatic arm_packed(input packed_s value, input packed_s expected);
    assert property (@(posedge clk) value === expected)
      packed_task_hits++;
    else
      $error("Automatic packed-struct task formal lost X/Z value");
  endtask

  task automatic arm_function_return(input logic [3:0] value,
                                     input logic [3:0] expected);
    assert property (@(posedge clk) identity_fourstate(value) === expected)
      function_return_task_hits++;
    else
      $error("Automatic task lost four-state function return");
  endtask

  task automatic drive_output(output logic [3:0] value, input bit drive_z);
    value = drive_z ? 4'bz010 : 4'bx001;
  endtask

  task automatic update_inout(inout logic [3:0] value);
    value = 4'bz011;
  endtask

  task automatic drive_twostate_output(output logic [6:0] value);
    value = 7'h55;
  endtask

  task automatic update_twostate_inout(inout logic [6:0] value);
    value ^= 7'h7f;
  endtask

  function automatic logic [3:0] drive_function_twostate_output(output logic [6:0] value);
    value = 7'h2a;
    return 4'bx01z;
  endfunction

  function automatic logic [3:0] update_function_twostate_inout(inout logic [6:0] value);
    value ^= 7'h7f;
    return 4'bz10x;
  endfunction

  task automatic update_ref(ref logic [3:0] value, input logic [3:0] next_value);
    value = next_value;
  endtask

  task automatic arm_function_capture(input logic [3:0] value,
                                      input bit expect_unknown);
    assert property (@(posedge clk) value_is_unknown(value) == expect_unknown)
      function_capture_hits++;
    else
      $error("Automatic function formal lost four-state value");
  endtask

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    source = 4'b1zx0;
    copied = source;
    composed = {source[1:0], 2'bz1};
    choose = 0;
    selected = choose ? 4'bz101 : 4'b10xz;
    choose4 = 1'bx;
    merged = choose4 ? 4'bz101 : 4'bz111;
    bitwise = 4'b1zx0 & 4'b0101;
    logic_x = 1'bx;
    vector_condition = 4'bx001;
    arithmetic_known = 4'd3;
    arithmetic_unknown = 4'bx001;
    power_base_unsigned = 8'd3;
    power_base_signed = -8'sd2;
    power_exponent_unsigned = 3'd3;
    power_exponent_signed = 3'sd3;
    power_unknown_base = 8'b0000x011;
    power_unknown_exponent = 3'bx11;
    power_uu = power_base_unsigned ** power_exponent_unsigned;
    power_us = power_base_unsigned ** power_exponent_signed;
    power_su = power_base_signed ** power_exponent_unsigned;
    power_ss = power_base_signed ** power_exponent_signed;
    power_unknown_base_result = power_unknown_base ** power_exponent_unsigned;
    power_unknown_exponent_result = power_base_unsigned ** power_unknown_exponent;
    shift_unknown = 2'bx1;
    shift_signed_z = 4'bz100;
    shifted_signed_z = shift_signed_z >>> 1;
    inside_unknown = 4'bx001;
    reduce_or_unknown = |4'b0x00;
    reduce_or_known = |4'b0x01;
    reduce_and_unknown = &4'b1x11;
    reduce_and_known = &4'b1x10;
    reduce_xor_unknown = ^4'b10x0;
    replicate_source = 2'bx1;
    replicated_unknown = {2{replicate_source}};
    replicated_known = {2{2'b01}};
    index_source = 4'b0101;
    index_unknown = 2'bx1;
    index_known = 2'd2;
    selected_unknown_index = index_source[index_unknown];
    selected_known_index = index_source[index_known];
    partial_written = 4'b0000;
    partial_written[2] = 1'bx;
    partial_written[1:0] = 2'bz1;
    partial_index = 2'd3;
    partial_written[partial_index] = 1'bz;
    dynamic_partial_written = 4'b0000;
    partial_logic_index = 2'd1;
    dynamic_partial_written[partial_logic_index] = 1'bx;
    partial_logic_index = 2'bx0;
    dynamic_partial_written[partial_logic_index] = 1'bz;
    packed_value = '0;
    packed_value.head = 2'bx1;
    packed_value.tail = 2'bz0;
    packed_value.head[0] = 1'bz;
    packed_union.raw = 4'bz10x;
    packed_array = '0;
    packed_array[1] = 2'bxz;
    arm_packed(packed_value, packed_s'(4'bxzz0));
    drive_output(task_output_x, 0);
    drive_output(task_output_z, 1);
    task_inout_value = 4'bx100;
    update_inout(task_inout_value);
    drive_twostate_output(task_twostate_output);
    task_twostate_inout = 7'h19;
    update_twostate_inout(task_twostate_inout);
    `checkd(task_twostate_output, 7'h55);
    `checkd(task_twostate_inout, 7'h66);
    function_writable_result = drive_function_twostate_output(function_twostate_output);
    `checkd(function_twostate_output, 7'h2a);
    `checkd(function_writable_result === 4'bx01z, 1);
    function_twostate_inout = 7'h35;
    function_writable_result = update_function_twostate_inout(function_twostate_inout);
    `checkd(function_twostate_inout, 7'h4a);
    `checkd(function_writable_result === 4'bz10x, 1);
    task_ref_value = 4'b0011;
    update_ref(task_ref_value, 4'bzx10);
    capture_start = 1;
    capture_value = 4'bx001;
    capture_expect_unknown = 1;
    arm_task_capture(4'bx001, 1);
    arm_task_capture(4'b0010, 0);
    arm_task_capture(.expect_unknown(1), .value(4'bz010));
    arm_task_capture(source, 1);
    arm_task_case(4'bx001, 4'bx001);
    arm_task_case(4'bz010, 4'bz010);
    arm_task_local(4'bx001, 1);
    arm_task_local(4'b0010, 0);
    arm_function_capture(4'bz001, 1);
    arm_function_capture(4'b0010, 0);
    arm_function_return(4'bx011, 4'bx011);
    arm_function_return(4'bz100, 4'bz100);
    /* verilator lint_off WIDTHTRUNC */
    vector_selected = vector_condition ? 4'bz101 : 4'bz111;
    /* verilator lint_on WIDTHTRUNC */
    data = 1'bx;
    tick();
    data = 1'bz;
    capture_value = 4'b0010;
    capture_expect_unknown = 0;
    tick();
    data = 1'b1;
    capture_start = 0;
    tick();
    choose = 1;
    selected = choose ? 4'bz101 : 4'b10xz;
    data = 1'bx;
    tick();
    data = 1'b0;
    tick();
    data = 1'b0;
    tick();
    #1;
    `checkd(truth_passes, 1);
    `checkd(truth_failures, 5);
    `checkd(unknown_hits, 3);
    `checkd(case_x_hits, 2);
    `checkd(case_z_hits, 1);
    `checkd(logical_x_failures, 6);
    `checkd(antecedent_failures, 1);
    `checkd(consequent_passes, 1);
    `checkd(consequent_failures, 5);
    `checkd(truth_cover_hits, 1);
    `checkd(disable_failures, 5);
    `checkd(copy_hits, 6);
    `checkd(concat_hits, 6);
    `checkd(select_false_hits, 3);
    `checkd(select_true_hits, 3);
    `checkd(merge_hits, 6);
    `checkd(bitwise_hits, 6);
    `checkd(literal_unknown_hits, 6);
    `checkd(bitwise_unknown_hits, 6);
    `checkd(logical_z_failures, 6);
    `checkd(logand_false_failures, 6);
    `checkd(logor_true_passes, 6);
    `checkd(lognot_unknown_hits, 6);
    `checkd(logand_unknown_hits, 6);
    `checkd(logor_unknown_hits, 6);
    `checkd(vector_select_hits, 6);
    `checkd(arithmetic_known_hits, 6);
    `checkd(arithmetic_unknown_hits, 6);
    `checkd(power_known_hits, 6);
    `checkd(power_unknown_hits, 6);
    `checkd(relational_known_hits, 6);
    `checkd(relational_unknown_hits, 6);
    `checkd(shift_known_hits, 6);
    `checkd(shift_unknown_hits, 6);
    `checkd(shift_left_z_hits, 6);
    `checkd(shift_right_z_hits, 6);
    `checkd(shift_signed_z_hits, 6);
    `checkd(inside_wild_hits, 6);
    `checkd(inside_unknown_hits, 6);
    `checkd(inside_mismatch_failures, 6);
    `checkd(wildeq_wild_hits, 6);
    `checkd(wildeq_unknown_hits, 6);
    `checkd(wildneq_true_hits, 6);
    `checkd(auto_capture_hits, 2);
    `checkd(task_capture_hits, 4);
    `checkd(task_case_hits, 2);
    `checkd(task_local_hits, 2);
    `checkd(function_capture_hits, 2);
    `checkd(task_output_x_hits, 6);
    `checkd(task_output_z_hits, 6);
    `checkd(task_inout_hits, 6);
    `checkd(task_ref_hits, 6);
    `checkd(function_const_ref_hits, 6);
    `checkd(function_return_x_hits, 6);
    `checkd(function_return_z_hits, 6);
    `checkd(function_return_pair_hits, 6);
    `checkd(function_return_nested_hits, 6);
    `checkd(function_return_dynamic_hits, 6);
    `checkd(function_return_task_hits, 2);
    `checkd(function_return_noarg_hits, 6);
    `checkd(reduce_or_unknown_hits, 6);
    `checkd(reduce_or_known_hits, 6);
    `checkd(reduce_and_unknown_hits, 6);
    `checkd(reduce_and_known_hits, 6);
    `checkd(reduce_xor_unknown_hits, 6);
    `checkd(replicate_unknown_hits, 6);
    `checkd(replicate_known_hits, 6);
    `checkd(unknown_index_hits, 6);
    `checkd(known_index_hits, 6);
    `checkd(partial_write_hits, 6);
    `checkd(dynamic_partial_write_hits, 6);
    `checkd(packed_value_hits, 6);
    `checkd(packed_member_hits, 6);
    `checkd(packed_union_hits, 6);
    `checkd(packed_array_hits, 6);
    `checkd(packed_task_hits, 1);
    `checkd(packed_function_hits, 6);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
