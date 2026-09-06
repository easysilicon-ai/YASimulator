// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Antmicro
// SPDX-License-Identifier: CC0-1.0

// Test to assert that property argument type is not retained from
// the previous variable and is not causing errors

module t (
    input clk
);
  bit a = 0;
  bit b = 0;
  int cyc = 0;
  int pass_count = 0;

  genvar i;
  property prop(prop_arg);
    @(posedge clk) (prop_arg |-> prop_arg);
  endproperty

  wire w;
  property prop2(prop_arg);
    @(posedge clk) (prop_arg |-> prop_arg);
  endproperty

  sequence seq_ab;
    a ##1 b;
  endsequence

  sequence seq_typed(sequence actual_seq);
    actual_seq;
  endsequence

  property prop_typed_seq(sequence actual_seq);
    @(posedge clk) actual_seq;
  endproperty

  property prop_typed_prop(property actual_prop);
    actual_prop;
  endproperty

  a_typed_sequence: assert property (prop_typed_seq(seq_typed(seq_ab)))
    pass_count++;
  else $error("Typed sequence formal did not match");

  a_typed_property: assert property (prop_typed_prop(prop_typed_seq(seq_ab)))
    pass_count++;
  else $error("Typed property formal did not match");

  always @(negedge clk) begin
    cyc++;
    if (cyc == 1) begin
      a = 1;
    end
    else if (cyc == 2) begin
      a = 0;
      b = 1;
    end
    else if (cyc == 3) begin
      b = 0;
    end
    else if (cyc == 4) begin
      if (pass_count != 2) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
