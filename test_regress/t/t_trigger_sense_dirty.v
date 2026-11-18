// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Sense trigger words are skipped while none of their variables was written.  Every kind of
// writer must still wake the processes waiting on a variable: delayed and nonblocking writes,
// continuous assignments, partial selects, functions, hierarchical writes from tasks, class
// writes through virtual interfaces, events, array elements, and force/release.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface bus_if;
  logic [7:0] data;
  logic valid;
endinterface

class Driver;
  virtual bus_if vif;
  function new(virtual bus_if vif);
    this.vif = vif;
  endfunction
  task send(logic [7:0] value);
    vif.data = value;
    vif.valid = 1'b1;
    #1;
    vif.valid = 1'b0;
  endtask
endclass

module sub;
  logic [3:0] hier;
  int hier_wakes = 0;
  always @(hier) hier_wakes++;
endmodule

module t;
  logic clk = 1'b0;
  logic [7:0] a = 8'h0;
  logic [7:0] b = 8'h0;
  wire [7:0] sum = a + b;
  logic [7:0] part = 8'h0;
  logic [7:0] nba = 8'h0;
  logic [7:0] func_out = 8'h0;
  logic [7:0] mem[4];
  logic forced = 1'b0;
  event ev;

  int clk_posedges = 0;
  int sum_changes = 0;
  int part_changes = 0;
  int nba_changes = 0;
  int func_changes = 0;
  int mem_changes = 0;
  int forced_changes = 0;
  int ev_wakes = 0;
  int bus_wakes = 0;
  logic [3:0] undriven;  // Sensed, never written
  int undriven_wakes = 0;
  logic [7:0] task_nba = 8'h0;  // Written by a nonblocking assignment in a task
  int task_nba_wakes = 0;
  // Enough independent triggers to fill whole sense words
  logic [127:0] lanes = '0;
  int lane_wakes[128];

  bus_if bus ();
  sub u_sub ();
  Driver drv;

  always #5 clk = ~clk;
  always @(posedge clk) clk_posedges++;
  always @(sum) sum_changes++;
  always @(part) part_changes++;
  always @(posedge clk) nba <= nba + 8'd3;
  always @(nba) nba_changes++;
  always @(func_out) func_changes++;
  always @(mem[2]) mem_changes++;
  always @(forced) forced_changes++;
  always @(ev) ev_wakes++;
  always @(posedge bus.valid) bus_wakes++;
  always @(undriven) undriven_wakes++;
  always @(task_nba) task_nba_wakes++;
  for (genvar i = 0; i < 128; ++i) begin : g_lane
    always @(lanes[i]) lane_wakes[i]++;
  end

  function automatic void set_func(logic [7:0] value);
    func_out = value;
  endfunction

  task automatic set_task_nba(logic [7:0] value);
    task_nba <= value;
  endtask

  task automatic poke_sub(logic [3:0] value);
    u_sub.hier = value;
  endtask

  initial begin
    drv = new(bus);
    mem[0] = 0;
    mem[1] = 0;
    mem[2] = 0;
    mem[3] = 0;
    #2;
    a = 8'd1;  // sum changes
    #2;
    b = 8'd2;  // sum changes
    #2;
    a = 8'd1;  // same value: no change
    #2;
    part[3] = 1'b1;  // partial select
    #2;
    part[3] = 1'b1;  // same value
    #2;
    set_func(8'h55);
    #2;
    set_func(8'h55);  // same value
    #2;
    poke_sub(4'h3);
    #2;
    poke_sub(4'h4);
    #2;
    mem[1] = 8'h1;  // other element
    #2;
    mem[2] = 8'h7;
    #2;
    force forced = 1'b1;
    #2;
    release forced;
    forced = 1'b0;
    #2;
    ->ev;
    #2;
    ->ev;
    #2;
    drv.send(8'h12);
    #2;
    drv.send(8'h34);
    #2;
    set_task_nba(8'h11);
    #2;
    set_task_nba(8'h11);  // same value
    #2;
    set_task_nba(8'h22);
    #2;
    `checkd(undriven_wakes, 1);
    `checkd(task_nba_wakes, 3);
    for (int k = 0; k < 128; k += 3) lanes[k] = 1'b1;
    #2;
    for (int k = 0; k < 128; k += 6) lanes[k] = 1'b0;
    #2;
    for (int k = 0; k < 128; ++k) begin
      `checkd(lane_wakes[k], (k % 6 == 0) ? 3 : (k % 3 == 0) ? 2 : 1);
    end
    // Each waiter also wakes once at time 0, when its variable leaves X
    `checkd(sum_changes, 3);
    `checkd(sum, 8'd3);
    `checkd(part_changes, 2);
    `checkd(func_changes, 2);
    `checkd(u_sub.hier_wakes, 3);
    `checkd(mem_changes, 2);
    `checkd(forced_changes, 3);
    `checkd(ev_wakes, 2);
    `checkd(bus_wakes, 2);
    `checkd(bus.data, 8'h34);
    // The clock and the nonblocking counter keep running throughout
    `checkd(clk_posedges, int'(($time + 5) / 10));
    `checkd(nba_changes, clk_posedges + 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
