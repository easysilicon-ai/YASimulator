// DESCRIPTION: Verilator: Test repeated randomization with a small inside set
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class item;
  rand bit [31:0] addr;
  rand bit [31:0] data;
  rand bit is_write;
  rand bit [3:0] strobe;

  constraint addr_c {
    addr inside {32'h0, 32'h4, 32'h8, 32'hc, 32'h10};
  }
endclass

module t;
  initial begin
    automatic item obj = new;
    bit [4:0] seen;
    int randomize_result;

    repeat (20) begin
      randomize_result = obj.randomize();
      `checkh(randomize_result, 1)
      case (obj.addr)
        32'h0: seen[0] = 1;
        32'h4: seen[1] = 1;
        32'h8: seen[2] = 1;
        32'hc: seen[3] = 1;
        32'h10: seen[4] = 1;
        default: `stop;
      endcase
    end
    if ($countones(seen) < 2) `stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
