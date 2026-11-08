// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%h exp=%h\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Watcher;
  event kick;
  int count = 0;
  task run();
    repeat (2) begin
      @(kick);
      ++count;
    end
  endtask
endclass

module t;
  logic [192:0] drive = '0;
  logic [192:0] seen = '0;
  Watcher watcher;

  for (genvar i = 0; i < 193; ++i) begin : g
    initial begin
      repeat (2) begin
`ifdef TEST_READY_TRUE
        wait (drive[i]);
`else
        @(posedge drive[i]);
`endif
        seen[i] = ~seen[i];
`ifdef TEST_READY_TRUE
        wait (!drive[i]);
`endif
      end
    end
  end

  initial begin
    watcher = new;
    fork
      watcher.run();
    join_none
    #1;
    for (int round = 0; round < 2; ++round) begin
      for (int i = 0; i < 193; ++i) begin
        drive[i] = 1'b1;
        #1;
        drive[i] = 1'b0;
        #1;
      end
      if (round == 0) begin
        `checkh(seen, {193{1'b1}});
      end else begin
        `checkh(seen, {193{1'b0}});
      end
      ->watcher.kick;
      #1;
      `checkd(watcher.count, round + 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
