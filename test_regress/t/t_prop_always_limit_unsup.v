// DESCRIPTION: Verilator: Bounded temporal always unroll-limit diagnostic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (input clk);
  logic a;
  logic b;

  assert property (@(posedge clk) always [0:1024] (a |-> ##1 b));

  assert property (@(posedge clk)
      always [0:1] ((a ##1 b) or (a ##[1:1025] b)));

  assert property (@(posedge clk)
      always [0:1] ((a ##[1:33] b) and (a ##[1:33] b)));

  assert property (@(posedge clk)
      always [0:1] (a within (a ##1024 b)));

  assert property (@(posedge clk)
      always [0:1] ((a ##[1:33] b) intersect (a ##[1:33] b)));

endmodule
