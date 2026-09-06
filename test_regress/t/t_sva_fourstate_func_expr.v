// DESCRIPTION: Verilator: Four-state function returns in module expressions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%p exp=%p\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module fourstate_sink #(
  parameter int WIDTH = 5
) (
  input logic [WIDTH-1:0] in_value,
  output logic [WIDTH-1:0] out_value
);
  assign out_value = in_value;
endmodule

module t;
  logic clk = 0;
  logic [2:0] source;
  wire [4:0] assigned_value;
  wire [4:0] port_value;
  logic [3:0] system_source;
  wire [3:0] system_value;
  int cover_hits = 0;

  function automatic logic [4:0] make_value(input logic [2:0] value);
    return {value[2], 1'bx, value[1], 1'bz, value[0]};
  endfunction

  function automatic int impure_index();
    return $urandom_range(0, 0);
  endfunction

  function automatic bit impure_bit();
    return bit'($urandom_range(1, 1));
  endfunction

  assign assigned_value = make_value(source);

  fourstate_sink sink (
    .in_value(make_value(source)),
    .out_value(port_value)
  );

  fourstate_sink #(.WIDTH(4)) system_sink (
    .in_value({$onehot(system_source[impure_index() +: 3]),
               $onehot0(system_source[impure_index() +: 3]),
               $countones(system_source[impure_index() +: 3]) == 1,
               $countbits({impure_bit(), system_source[2:0]}, '1) == 2}),
    .out_value(system_value)
  );

  c_expr: cover property (@(posedge clk)
                          assigned_value === port_value
                          && $isunknown(assigned_value)) cover_hits++;

  initial begin
    source = 3'b101;
    system_source = 4'b0010;
    #1;
    `checkh(assigned_value, 5'b1x0z1);
    `checkh(port_value, 5'b1x0z1);
    `checkh(system_value, 4'b1111);

    source = 3'b010;
    #1;
    `checkh(assigned_value, 5'b0x1z0);
    `checkh(port_value, 5'b0x1z0);

    source = 3'bx1z;
    #1;
    `checkh(assigned_value, 5'bxx1zz);
    `checkh(port_value, 5'bxx1zz);

    clk = 1;
    #1;
    `checkh(cover_hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
