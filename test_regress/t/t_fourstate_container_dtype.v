// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [7:0] queue[$];
  logic [7:0] fixed[2];

  initial begin
    queue = '{8'h11, 8'h22};
    fixed = queue;
    if (fixed[0] !== 8'h11 || fixed[1] !== 8'h22) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
