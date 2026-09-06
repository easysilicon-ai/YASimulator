// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input int runtime_count
);

  assert property (@(posedge clk) nexttime [-1] 1'b1);
  assert property (@(posedge clk) nexttime [runtime_count] 1'b1);

endmodule
