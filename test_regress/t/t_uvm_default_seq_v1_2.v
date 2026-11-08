// DESCRIPTION: Verilator: UVM 1.2 phase default sequence test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

package default_seq_pkg;
  import uvm_pkg::*;

  bit sequence_ran;

  class default_seq extends uvm_sequence #(uvm_sequence_item);
    `uvm_object_utils(default_seq)

    function new(string name = "default_seq");
      super.new(name);
    endfunction

    task body();
      sequence_ran = 1;
      `uvm_info("DEFAULT_SEQ", "phase default sequence ran", UVM_LOW)
    endtask
  endclass

  class default_seq_env extends uvm_env;
    `uvm_component_utils(default_seq_env)

    uvm_sequencer #(uvm_sequence_item) sequencer;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      sequencer = uvm_sequencer #(uvm_sequence_item)::type_id::create("sequencer", this);
    endfunction
  endclass

  class default_seq_test extends uvm_test;
    `uvm_component_utils(default_seq_test)

    default_seq_env env;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      uvm_config_db#(uvm_object_wrapper)::set(
          this, "env.sequencer.main_phase", "default_sequence", default_seq::type_id::get());
      env = default_seq_env::type_id::create("env", this);
    endfunction

    task main_phase(uvm_phase phase);
      phase.raise_objection(this);
      #1;
      if (!sequence_ran) uvm_report_fatal("DEFAULT_SEQ", "phase default sequence did not run");
      `uvm_info("DEFAULT_SEQ", "UVM DEFAULT SEQUENCE TEST PASSED", UVM_LOW)
      phase.drop_objection(this);
    endtask
  endclass
endpackage

module t;
  import uvm_pkg::*;
  import default_seq_pkg::*;

  initial run_test("default_seq_test");
endmodule
