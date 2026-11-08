// DESCRIPTION: Verilator: Four-state continuous assignment to concatenated wires
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-License-Identifier: CC0-1.0

interface eth_if;
  logic [15:0] rx_lane;
  logic [15:0] tx_lane;
endinterface

module bfm(eth_if if_port);
  logic [1:0] direction;
  logic [7:0] interface_select;
  wire lhs;
  wire rhs;
  wire [1:0] swapped;

  assign {lhs, rhs}
      = direction == 2'b01
            ? (interface_select == 8'h82
                   ? if_port.tx_lane[2:1]
                   : interface_select == 8'h89 ? if_port.tx_lane[6:5] : 2'bzz)
            : direction == 2'b10
                  ? (interface_select == 8'h82
                         ? if_port.rx_lane[2:1]
                         : interface_select == 8'h89 ? if_port.rx_lane[6:5] : 2'bzz)
                  : 2'bzz;
  // Splitting an assignment whose RHS also reads an LHS net requires generated temporary nets.
  assign {swapped[1], swapped[0]} = {swapped[0], swapped[1]};

  task automatic check(input logic [1:0] expected);
    #1;
    if ({lhs, rhs} !== expected) $stop;
  endtask

  initial begin
    if_port.tx_lane = 16'h0123;
    if_port.rx_lane = 16'h4567;
    direction = 2'b01;
    interface_select = 8'h82;
    check(if_port.tx_lane[2:1]);
    direction = 2'b10;
    interface_select = 8'h89;
    check(if_port.rx_lane[6:5]);
    direction = 2'b00;
    check(2'bzz);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

module t;
  eth_if if_port();
  bfm bfm_i(if_port);
endmodule
