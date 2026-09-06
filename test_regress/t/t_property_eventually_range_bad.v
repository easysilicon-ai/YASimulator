// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int dynamic_bound;

  assert property (@(posedge clk) s_eventually [dynamic_bound:2] 1'b1);
  assert property (@(posedge clk) s_eventually [0:dynamic_bound] 1'b1);
  assert property (@(posedge clk) s_eventually [-1:2] 1'b1);
  assert property (@(posedge clk) s_eventually [0:-1] 1'b1);
  assert property (@(posedge clk) s_eventually [3:2] 1'b1);
  assert property (@(posedge clk) s_eventually [64'h1_0000_0000:64'h1_0000_0000]
                   1'b1);
  assert property (@(posedge clk) s_eventually [0:64'h1_0000_0000] 1'b1);
endmodule
