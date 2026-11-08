// DESCRIPTION: Verilator: Independent library ABI and virtual interface declarations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface Link;
  bit data;
endinterface

module t;
  Link bus();
  LibraryLink library_bus();
  LibraryLink peer_bus();
  ConfigLink config_bus();
  StaticLink static_bus();
  CellBank left_bank();
  CellBank right_bank();
  always #1 begin
    library_bus.clk = ~library_bus.clk;
    peer_bus.clk = ~peer_bus.clk;
    config_bus.clk = ~config_bus.clk;
    static_bus.clk = ~static_bus.clk;
  end
  initial begin
    library_types::Getter#(virtual Link) getter;
    library_types::Worker worker;
    library_types::InterfaceWorker interface_worker;
    library_types::ConfigReader reader;
    library_types::StaticWorker static_worker;
    library_types::CellReader left_reader;
    library_types::CellReader right_reader;
    virtual CellLink left;
    virtual CellLink right;
    virtual CellLink last;
    virtual CellLink fixed_child;
    virtual Link link;
    getter = new(bus);
    worker = new;
    link = getter.get();
    link.data = 1;
    worker.run();
    interface_worker = new(library_bus);
    interface_worker.cfg = new(config_bus);
    reader = new;
    config_bus.data = 40;
    library_bus.data = 11;
    interface_worker.run();
    `checkd(interface_worker.read_data(), 18);
    `checkd(reader.read_data(interface_worker.cfg), 43);
    interface_worker.drive(31);
    `checkd(interface_worker.read_data(), 31);
    `checkd(interface_worker.read_sampled(), 31);
    interface_worker.vif = peer_bus;
    interface_worker.drive(63);
    `checkd(peer_bus.data, 63);
    `checkd(interface_worker.read_sampled(), 63);
    `checkd(library_bus.data, 31);
    interface_worker.vif = library_bus;
    library_bus.data = 0;
    interface_worker.drive(31);
    `checkd(interface_worker.read_data(), 31);
    `checkd(interface_worker.read_sampled(), 31);
    static_worker = new;
    library_types::StaticHolder::vif = static_bus;
    static_bus.data = 50;
    static_worker.run();
    `checkd(static_bus.data, 55);
    left_reader = new(left_bank);
    right_reader = new(right_bank);
    left = left_reader.get_child(1);
    right = right_reader.get_child(2);
    last = left_reader.get_child(3);
    left.data = 33'h1_2345_6789;
    right.data = 33'h0_abcdef01;
    last.data = 33'h1_0000_0001;
    `checkd(left_bank.leaves[1].data, 33'h1_2345_6789);
    `checkd(right_bank.leaves[2].data, 33'h0_abcdef01);
    `checkd(left_bank.leaves[3].data, 33'h1_0000_0001);
    `checkd(left_bank.leaves[2].data, 0);
    `checkd(right_bank.leaves[1].data, 0);
    fixed_child = right_reader.get_fixed_child();
    fixed_child.data = 33'h1_2222_3333;
    `checkd(left_bank.leaves[2].data, 33'h1_2222_3333);
    `checkd(right_bank.leaves[2].data, 33'h0_abcdef01);
    `checkd(bus.data, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
