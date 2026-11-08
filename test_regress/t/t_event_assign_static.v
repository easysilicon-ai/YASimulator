// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  event source;
  event alias_event;

  initial begin
    alias_event = source;
    fork
      begin
        #1 -> source;
      end
      begin
        @alias_event;
        if (!source.triggered || !alias_event.triggered) $stop;
        $write("*-* All Finished *-*\n");
        $finish;
      end
    join
  end
endmodule
