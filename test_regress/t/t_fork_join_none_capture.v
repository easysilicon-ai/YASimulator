// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 by Antmicro Ltd.
// SPDX-License-Identifier: CC0-1.0

module test;
  mailbox #(int) mbox;
  bit seen10;
  bit seen30;

  initial begin
    mbox = new();
    mbox.put(10);
    mbox.put(30);

    repeat (2) begin
      automatic int item;
      mbox.get(item);
      fork
        begin
          // Both branches suspend before reading the capture.  Re-entering the extracted fork
          // task must not overwrite an earlier invocation's coroutine argument.
          #1;
          if (item == 10) seen10 = 1;
          else if (item == 30) seen30 = 1;
          else $stop;
        end
      join_none
    end

    #2;
    if (!seen10 || !seen30) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
