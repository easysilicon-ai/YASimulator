// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2025 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class uvm_process_guard #(
    type T = int
);
  T m_context;
  extern function T get_context();
  extern function new(T ctxt);
endclass

// When this moves into class, note it's not uvm_process_guard#()::T
// but rather the T specific to the parameterized class
function uvm_process_guard::T uvm_process_guard::get_context();
  return this.m_context;
endfunction

function uvm_process_guard::new(uvm_process_guard::T ctxt);
  this.m_context = ctxt;
endfunction : new

class queue_default_constructor;
  int count;
  extern function new(int values[$] = '{});
endclass

function queue_default_constructor::new(int values[$] = '{});
  count = values.size();
endfunction : new

interface extern_vif;
  logic signal;
endinterface

class virtual_interface_argument;
  extern virtual function void set_vif(virtual extern_vif vif);
endclass

function void virtual_interface_argument::set_vif(virtual extern_vif vif);
endfunction

class uvm_sequence_base;
  typedef uvm_process_guard#(uvm_sequence_base) m_guard_t;
endclass

module t;
  initial begin
    uvm_sequence_base c;
    queue_default_constructor q;
    c = new;
    q = new;
    if (q.count != 0) $stop;
    $finish;
  end
endmodule
