// DESCRIPTION: Verilator: Four-state top-level A/B C++ ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input  logic        in1,
    input  logic [32:0] in33,
    input  logic [64:0] in65,
    output logic        out1,
    output logic [32:0] out33,
    output logic [64:0] out65,
    inout  tri   [6:0]  io7,
    output logic [6:0]  io7_observed
);
  always_comb begin
    out1 = in1;
    out33 = in33;
    out65 = in65;
    io7_observed = io7;
  end
endmodule
