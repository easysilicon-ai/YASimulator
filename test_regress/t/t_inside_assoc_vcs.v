// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2020 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class constrained_value;
  rand int value;
  int allowed[int];

  function new();
    allowed[3] = 12;
    allowed[9] = 17;
    allowed[20] = 31;
  endfunction

  constraint value_c { value inside {allowed}; }
endclass

module t;
  int assoc[int];
  constrained_value item;

  initial begin
    assoc[5] = 10;
    assoc[2] = 20;
    `checkd(10 inside {assoc}, 1);
    `checkd(20 inside {assoc}, 1);
    `checkd(5 inside {assoc}, 0);

    item = new();
    repeat (20) begin
      `checkd(item.randomize(), 1);
      `checkd(item.value inside {item.allowed}, 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
