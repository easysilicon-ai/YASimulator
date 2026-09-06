// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input logic input_net,
    output [6:0] packed_output_net,
    output scalar_output_net,
    output wire [2:0] explicit_output_net
);

  wire input_net;
  wire [6:0] packed_output_net;
  wire scalar_output_net;
  wire [2:0] explicit_output_net;

  assign packed_output_net = {7{input_net}};
  assign scalar_output_net = input_net;
  assign explicit_output_net = {3{input_net}};

endmodule
