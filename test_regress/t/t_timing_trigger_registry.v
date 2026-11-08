// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  import "DPI-C" function void t_timing_trigger_registry_dpi_check();

  initial begin
    #1;
    t_timing_trigger_registry_dpi_check();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
