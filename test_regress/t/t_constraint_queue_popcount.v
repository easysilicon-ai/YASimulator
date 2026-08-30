// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

class Tx;
  rand bit [6:0] count;
  rand bit [63:0] strobes[$:256];

  constraint count_c { count inside {[1:4]}; }
  constraint size_c { strobes.size() == 32; }
  constraint ones_c { foreach (strobes[i]) $countones(strobes[i]) == count; }
  constraint order_c { solve count before strobes; }
endclass

module t;
  initial begin
    automatic Tx obj = new;
    automatic int randomize_result;
    repeat (2) begin
      randomize_result = obj.randomize();
      `checkd(randomize_result, 1)
      `checkd(obj.count inside {[1:4]}, 1)
      `checkd(obj.strobes.size(), 32)
      foreach (obj.strobes[i]) begin
        `checkd($countones(obj.strobes[i]), obj.count)
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
