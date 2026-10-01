// DESCRIPTION: Verilator: std::randomize in parameterized module function
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module rand_delay #(parameter int WIDTH = 64) (output logic [WIDTH-1:0] data_o);
  function automatic logic [WIDTH-1:0] make_data();
    logic [WIDTH-1:0] data;
    if (std::randomize(data) == 0) $fatal(1, "randomization failed");
    return data;
  endfunction

  initial data_o = make_data();
endmodule

module t;
  logic [63:0] first;
  logic [64:0] second;
  rand_delay #(.WIDTH(64)) a (.data_o(first));
  rand_delay #(.WIDTH(65)) b (.data_o(second));
endmodule
