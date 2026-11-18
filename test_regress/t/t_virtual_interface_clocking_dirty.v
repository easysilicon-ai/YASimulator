// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Clocking block drives through virtual interfaces write internal drive flags of the
// interface instance, which the drive processes are sensitive to.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface bus_if (input logic clk);
  logic [6:0] data;
  logic valid;
  clocking cb @(posedge clk);
    output data;
    output valid;
  endclocking
endinterface

class Driver;
  virtual bus_if vif;
  function new(virtual bus_if vif);
    this.vif = vif;
  endfunction
  task drive(int n);
    for (int i = 1; i <= n; ++i) begin
      @(vif.cb);
      vif.cb.data <= 7'(i * 3);
      vif.cb.valid <= 1'(i % 2);
    end
  endtask
endclass

module t;
  localparam int N = 41;
  logic clk = 0;
  always #5 clk = ~clk;
  bus_if bus[N] (.clk(clk));
  virtual bus_if vifs[N];
  // Distinct values seen between clock edges, for the first and last instance
  int data0[$];
  int valid1[$];
  always @(negedge clk) begin
    if (data0.size() == 0 || data0[$] != int'(bus[0].data)) data0.push_back(int'(bus[0].data));
    if (valid1.size() == 0 || valid1[$] != int'(bus[N-1].valid))
      valid1.push_back(int'(bus[N-1].valid));
  end

  for (genvar g = 0; g < N; ++g) begin : g_vif
    initial vifs[g] = bus[g];
  end

  initial begin
    Driver drivers[N];
    #1;
    for (int i = 0; i < N; ++i) drivers[i] = new(vifs[i]);
    for (int i = 0; i < N; ++i) begin
      fork
        automatic int k = i;
        drivers[k].drive(13);
      join_none
    end
    wait fork;
    repeat (3) @(posedge clk);
    `checkd(bus[0].data, 7'(13 * 3));
    // Each drive takes effect at the clocking event it is made in
    `checkd(data0.size(), 13);
    for (int i = 0; i < 13; ++i) `checkd(data0[i], 3 * (i + 1));
    `checkd(valid1.size(), 13);
    for (int i = 0; i < 13; ++i) `checkd(valid1[i], (i + 1) % 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
