// -*- Verilog -*-
// DESCRIPTION: Verilator: UVM analysis port broadcasts to all implementations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t;
  import uvm_pkg::*;

  class packet extends uvm_sequence_item;
    `uvm_object_utils(packet)

    int value;

    function new(string name = "packet");
      super.new(name);
    endfunction
  endclass

  class producer extends uvm_component;
    `uvm_component_utils(producer)

    uvm_analysis_port #(packet) ap;

    function new(string name, uvm_component parent = null);
      super.new(name, parent);
      ap = new("ap", this);
    endfunction
  endclass

  class subscriber extends uvm_component;
    `uvm_component_utils(subscriber)

    uvm_analysis_imp #(packet, subscriber) imp;
    int total;

    function new(string name, uvm_component parent = null);
      super.new(name, parent);
      imp = new("imp", this);
    endfunction

    function void write(packet item);
      total += item.value;
    endfunction
  endclass

  class analysis_test extends uvm_test;
    `uvm_component_utils(analysis_test)

    producer prod;
    subscriber sub0;
    subscriber sub1;

    function new(string name, uvm_component parent = null);
      super.new(name, parent);
    endfunction

    virtual function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      prod = producer::type_id::create("prod", this);
      sub0 = subscriber::type_id::create("sub0", this);
      sub1 = subscriber::type_id::create("sub1", this);
    endfunction

    virtual function void connect_phase(uvm_phase phase);
      super.connect_phase(phase);
      prod.ap.connect(sub0.imp);
      prod.ap.connect(sub1.imp);
    endfunction

    virtual task run_phase(uvm_phase phase);
      packet item;
      phase.raise_objection(this);
      `checkd(prod.ap.size(), 2);
      item = new;
      item.value = 7;
      prod.ap.write(item);
      `checkd(sub0.total, 7);
      `checkd(sub1.total, 7);
      phase.drop_objection(this);
    endtask

    virtual function void report_phase(uvm_phase phase);
      super.report_phase(phase);
      $write("UVM ANALYSIS PORT TEST PASSED\n");
    endfunction
  endclass

  initial run_test("analysis_test");
endmodule
