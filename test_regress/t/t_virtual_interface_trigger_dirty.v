// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Interface members written through virtual interfaces, in every form that write
// tracking accepts, must still update their static readers and waiters when
// value-change triggers of unwritten members are skipped.

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface bus_if;
  logic [6:0] m0;
  logic [6:0] m1;
  logic [6:0] m2;
  logic [6:0] m3;
  logic [6:0] m4;
  logic [6:0] m5;
  logic [6:0] m6;
  logic [6:0] m7;
  logic [6:0] m8;
  logic [6:0] m9;
  function void set_m3(logic [6:0] value);
    m3 = value;
  endfunction
endinterface

interface mon_if;
  logic [12:0] sum;
endinterface

class Driver;
  virtual bus_if vif;
  virtual mon_if mon;
  int m5_wakeups;
  function new(virtual bus_if vif, virtual mon_if mon);
    this.vif = vif;
    this.mon = mon;
  endfunction
  task write_all(logic [6:0] base);
    vif.m0 = base;
    vif.m1 = base + 1;
    vif.m2 = base + 2;
    vif.set_m3(base + 3);
    vif.m4[3:0] = base[3:0] + 4'h4;
    vif.m4[6:4] = base[6:4] + 3'(base[3:0] > 4'hb);
    vif.m5 = base + 5;
    vif.m6 <= base + 6;
    vif.m7 = base + 7;
    vif.m8 = base + 8;
    vif.m9 = base + 9;
  endtask
  task count_m5();
    forever begin
      @(vif.m5);
      ++m5_wakeups;
    end
  endtask
endclass

module t;
  bus_if bus0 ();
  bus_if bus1 ();
  mon_if mon0 ();
  mon_if mon1 ();

  // Static readers of every member of both instances. The sums are observed through
  // virtual interfaces, so they cannot be folded into their readers.
  always_comb
    mon0.sum = 13'(bus0.m0) + 13'(bus0.m1) + 13'(bus0.m2) + 13'(bus0.m3) + 13'(bus0.m4)
             + 13'(bus0.m5) + 13'(bus0.m6) + 13'(bus0.m7) + 13'(bus0.m8) + 13'(bus0.m9);
  always_comb
    mon1.sum = 13'(bus1.m0) + 13'(bus1.m1) + 13'(bus1.m2) + 13'(bus1.m3) + 13'(bus1.m4)
             + 13'(bus1.m5) + 13'(bus1.m6) + 13'(bus1.m7) + 13'(bus1.m8) + 13'(bus1.m9);

  function automatic logic [12:0] expected(logic [6:0] base);
    expected = 0;
    for (int i = 0; i < 10; ++i) expected += 13'(7'(base + 7'(i)));
  endfunction

  Driver d0, d1;

  initial begin
    d0 = new(bus0, mon0);
    d1 = new(bus1, mon1);
    fork
      d0.count_m5();
      d1.count_m5();
    join_none
    #1;
    // Several bases, so carries between the partially written fields of m4 vary
    for (int i = 0; i < 7; ++i) begin
      d0.write_all(7'(8'h13 * i + 1));
      #1;
      `checkh(d0.mon.sum, expected(7'(8'h13 * i + 1)));
      `checkd(d0.m5_wakeups, i + 1);
      `checkd(d1.m5_wakeups, 0);
    end
    d1.write_all(7'h21);
    #1;
    `checkh(d1.mon.sum, expected(7'h21));
    `checkh(d0.mon.sum, expected(7'(8'h13 * 6 + 1)));
    `checkd(d1.m5_wakeups, 1);
    // Rewriting identical values must not wake waiters
    d1.write_all(7'h21);
    #1;
    `checkh(d1.mon.sum, expected(7'h21));
    `checkd(d1.m5_wakeups, 1);
    // A single member write through one handle
    d1.vif.m9 = 7'h01;
    #1;
    `checkh(d1.mon.sum, expected(7'h21) - 13'h2a + 13'h01);
    // Writes in the same time step through both handles
    d0.write_all(7'h35);
    d1.write_all(7'h4e);
    #1;
    `checkh(d0.mon.sum, expected(7'h35));
    `checkh(d1.mon.sum, expected(7'h4e));
    `checkd(d0.m5_wakeups, 8);
    `checkd(d1.m5_wakeups, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
