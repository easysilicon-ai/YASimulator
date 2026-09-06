// DESCRIPTION: Verilator: Four-state sampled value-change semantics
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  logic data = 1'bx;
  int stable_hits = 0;
  int changed_hits = 0;
  int rose_hits = 0;
  int fell_hits = 0;
  int unknown_hits = 0;
  int x_hits = 0;
  int z_hits = 0;

  c_stable: cover property (@(posedge clk) $stable(data)) stable_hits++;
  c_changed: cover property (@(posedge clk) $changed(data)) changed_hits++;
  c_rose: cover property (@(posedge clk) $rose(data)) rose_hits++;
  c_fell: cover property (@(posedge clk) $fell(data)) fell_hits++;
  c_unknown: cover property (@(posedge clk) $isunknown(data)) unknown_hits++;
  c_x: cover property (@(posedge clk) data === 1'bx) x_hits++;
  c_z: cover property (@(posedge clk) data === 1'bz) z_hits++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    data = 1'bx;
    tick();  // Default X -> X: stable
    data = 1'bz;
    tick();  // X -> Z: changed
    data = 1'bz;
    tick();  // Z -> Z: stable
    data = 1'b1;
    tick();  // Z -> 1: changed and rose
    data = 1'bx;
    tick();  // 1 -> X: changed, but neither rose nor fell
    data = 1'b0;
    tick();  // X -> 0: changed and fell
    data = 1'b0;
    tick();  // 0 -> 0: stable
    #1;
    `checkd(stable_hits, 3);
    `checkd(changed_hits, 4);
    `checkd(rose_hits, 1);
    `checkd(fell_hits, 1);
    `checkd(unknown_hits, 4);
    `checkd(x_hits, 2);
    `checkd(z_hits, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
