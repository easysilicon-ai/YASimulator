// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define WARN(a, b) a

`ifdef NEVER_DEFINED
  `WARN("id", $sformatf("unterminated");
`endif

module t;
  initial begin
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
