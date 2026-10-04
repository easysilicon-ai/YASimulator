// DESCRIPTION: Verilator: Preserve scoped four-state driver names across source order changes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module driver (
    input  logic a,
    input  logic b,
    output wire  y
);
  assign y = a;
  assign y = b;
endmodule

module t (
    input  logic       a,
    input  logic       b,
    output logic [7:0] y
);
`ifdef REVERSE_ORDER
  driver d7(a, b, y[7]);
  driver d6(a, b, y[6]);
  driver d5(a, b, y[5]);
  driver d4(a, b, y[4]);
  driver d3(a, b, y[3]);
  driver d2(a, b, y[2]);
  driver d1(a, b, y[1]);
  driver d0(a, b, y[0]);
`else
  driver d0(a, b, y[0]);
  driver d1(a, b, y[1]);
  driver d2(a, b, y[2]);
  driver d3(a, b, y[3]);
  driver d4(a, b, y[4]);
  driver d5(a, b, y[5]);
  driver d6(a, b, y[6]);
  driver d7(a, b, y[7]);
`endif
endmodule
