// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Cls;
  static int seen;

  static task launch(input int value);
    fork
      begin
        #1;
        seen |= value;
      end
    join_none
  endtask
endclass

module t;
  initial begin
    Cls::seen = 0;
    Cls::launch(1);
    Cls::launch(2);
    #2;
    if (Cls::seen != 3) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
