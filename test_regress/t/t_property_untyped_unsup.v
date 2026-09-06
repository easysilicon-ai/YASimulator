// DESCRIPTION: Verilator: Typed and untyped property/sequence formal arguments
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2022 Antmicro Ltd
// SPDX-License-Identifier: CC0-1.0

module untyped_param_child #(
    parameter int WIDTH = 1
) (
    input  bit               clk,
    input  logic [WIDTH-1:0] value,
    output int               hit = 0
);
  property cloned_actual(actual);
    @(posedge clk) $bits(actual) == WIDTH &&
        $bits(actual + 1'b1) == WIDTH && actual + 1'b1 == value + 1'b1;
  endproperty

  c_cloned_actual: cover property (cloned_actual(value))
    hit++;
endmodule

module t;
  bit clk = 0;
  int cyc = 0;
  logic [4:0] val = 0;
  int pass_count = 0;
  int fail_count = 0;
  int sequence_count = 0;
  int width_8_count = 0;
  int width_65_count = 0;
  int signed_8_ops_count = 0;
  int width_65_ops_count = 0;
  int sequence_8_ops_count = 0;
  int sequence_65_ops_count = 0;
  int nested_8_ops_count = 0;
  int nested_65_ops_count = 0;
  int dynamic_nested_8_count = 0;
  int dynamic_nested_65_count = 0;
  int param_8_count;
  int param_65_count;

  untyped_param_child #(.WIDTH(8)) u_param_8 (
      .clk(clk), .value(8'ha5), .hit(param_8_count));
  untyped_param_child #(.WIDTH(65)) u_param_65 (
      .clk(clk), .value(65'h1_2345_6789_abcd_ef01), .hit(param_65_count));

  initial forever #1 clk = ~clk;
  initial $assertvacuousoff;

  property check(cyc_mod_2, logic [4:0] expected, arg3 = 100,
                 untyped arg4 = byte'(25), arg5 = 5'd17);
    @(posedge clk) cyc % 2 == cyc_mod_2 |=>
        val == expected && $bits(arg3) == 32 && $bits(arg4) == 8 &&
        $bits(arg5) == 5 && arg3 + int'(arg4) + int'(arg5) == 142;
  endproperty

  property actual_width(logic gate, actual, int expected_bits,
                        untyped expected_value);
    @(posedge clk) gate && $bits(actual) == expected_bits &&
        $bits(expected_value) == expected_bits && actual === expected_value;
  endproperty

  property actual_ops(logic gate, actual, expected_sum, expected_shift,
                      bit expected_negative, int expected_bits);
    @(posedge clk) gate && $bits(actual + 1'b1) == expected_bits &&
        $bits(actual >>> 1) == expected_bits &&
        actual + 1'b1 === expected_sum &&
        (actual >>> 1) === expected_shift &&
        (actual < 0) == expected_negative;
  endproperty

  sequence typed_then_untyped(logic enable, untyped endpoint);
    enable ##1 endpoint;
  endsequence

  sequence sequence_ops(logic enable, actual, untyped expected_sum,
                        int expected_bits);
    enable ##1 $bits(actual + 1'b1) == expected_bits &&
        $bits(expected_sum) == expected_bits && actual + 1'b1 === expected_sum;
  endsequence

  property nested_actual_ops(actual, expected_sum, int expected_bits);
    $bits(actual + 1'b1) == expected_bits &&
        $bits(expected_sum) == expected_bits && actual + 1'b1 === expected_sum;
  endproperty

  property forward_actual_ops(logic gate, forwarded, untyped forwarded_sum,
                              int forwarded_bits);
    @(posedge clk) gate |->
        nested_actual_ops(forwarded, forwarded_sum, forwarded_bits);
  endproperty

  property dynamic_nested_actual_ops(logic gate, actual, untyped expected_sum,
                                     int expected_bits);
    int captured_bits;
    (gate, captured_bits = $bits(actual)) |->
        nested_actual_ops(actual, expected_sum, captured_bits) &&
        captured_bits == expected_bits;
  endproperty

  property direct_dynamic_forward(logic gate, forwarded, untyped forwarded_sum,
                                  int forwarded_bits);
    dynamic_nested_actual_ops(gate, forwarded, forwarded_sum, forwarded_bits);
  endproperty

  a_mixed_formals: assert property (check(0, 5'b11111))
    pass_count++;
  else
    fail_count++;

  c_sequence_formal: cover property (@(posedge clk)
      typed_then_untyped(cyc == 0, cyc == 1))
    sequence_count++;

  c_width_8: cover property (actual_width(cyc == 2, byte'(8'ha5), 8, 8'ha5))
    width_8_count++;

  c_width_65: cover property (actual_width(cyc == 2, 65'h1_2345_6789_abcd_ef01,
                                            65, 65'h1_2345_6789_abcd_ef01))
    width_65_count++;

  c_signed_8_ops: cover property (actual_ops(cyc == 3, byte'(-2), byte'(-1),
                                              byte'(-1), 1'b1, 8))
    signed_8_ops_count++;

  c_width_65_ops: cover property (
      actual_ops(cyc == 3, 65'h1_0000_0000_0000_0002,
                 65'h1_0000_0000_0000_0003, 65'h0_8000_0000_0000_0001,
                 1'b0, 65))
    width_65_ops_count++;

  c_sequence_8_ops: cover property (@(posedge clk)
      sequence_ops(cyc == 4, byte'(8'ha5), byte'(8'ha6), 8))
    sequence_8_ops_count++;

  c_sequence_65_ops: cover property (@(posedge clk)
      sequence_ops(cyc == 4, 65'h1_0000_0000_0000_0002,
                   65'h1_0000_0000_0000_0003, 65))
    sequence_65_ops_count++;

  c_nested_8_ops: cover property (
      forward_actual_ops(cyc == 6, byte'(8'h5a), byte'(8'h5b), 8))
    nested_8_ops_count++;

  c_nested_65_ops: cover property (
      forward_actual_ops(cyc == 6, 65'h0_ffff_ffff_ffff_fffe,
                          65'h0_ffff_ffff_ffff_ffff, 65))
    nested_65_ops_count++;

  c_dynamic_nested_8: cover property (@(posedge clk)
      direct_dynamic_forward(cyc == 7, byte'(8'h39), byte'(8'h3a), 8))
    dynamic_nested_8_count++;

  c_dynamic_nested_65: cover property (@(posedge clk)
      direct_dynamic_forward(cyc == 7, 65'h1_1111_2222_3333_4444,
                              65'h1_1111_2222_3333_4445, 65))
    dynamic_nested_65_count++;

  always @(negedge clk) begin
    cyc++;
    val = ~val;
    if (cyc == 10) begin
      if (pass_count != 5 || fail_count != 0 || sequence_count != 1 ||
          width_8_count != 1 || width_65_count != 1 ||
          signed_8_ops_count != 1 || width_65_ops_count != 1 ||
          sequence_8_ops_count != 1 || sequence_65_ops_count != 1 ||
          nested_8_ops_count != 1 || nested_65_ops_count != 1 ||
          dynamic_nested_8_count != 1 || dynamic_nested_65_count != 1 ||
          param_8_count != 10 || param_65_count != 10) begin
        $write("%%Error: pass=%0d fail=%0d sequence=%0d width8=%0d width65=%0d signed8ops=%0d width65ops=%0d sequence8ops=%0d sequence65ops=%0d nested8ops=%0d nested65ops=%0d dynamic8=%0d dynamic65=%0d param8=%0d param65=%0d\n",
               pass_count, fail_count, sequence_count, width_8_count, width_65_count,
               signed_8_ops_count, width_65_ops_count, sequence_8_ops_count,
               sequence_65_ops_count, nested_8_ops_count, nested_65_ops_count,
               dynamic_nested_8_count, dynamic_nested_65_count, param_8_count,
               param_65_count);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
