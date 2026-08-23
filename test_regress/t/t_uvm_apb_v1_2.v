// DESCRIPTION: Verilator: UVM 1.2 APB virtual-interface, clocking, predictor, and RAL test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

interface apb_if(input logic pclk);
  logic presetn;
  logic psel;
  logic penable;
  logic pwrite;
  logic [7:0] paddr;
  logic [31:0] pwdata;
  logic [31:0] prdata;
  logic pready;

  clocking master_cb @(posedge pclk);
    output psel, penable, pwrite, paddr, pwdata;
    input prdata, pready;
  endclocking

  clocking monitor_cb @(posedge pclk);
    input psel, penable, pwrite, paddr, pwdata, prdata, pready;
  endclocking
endinterface

module apb_slave(apb_if bus);
  logic [31:0] register0;

  assign bus.pready = 1'b1;
  assign bus.prdata = register0;

  always_ff @(posedge bus.pclk) begin
    if (!bus.presetn) register0 <= '0;
    else if (bus.psel && bus.penable && bus.pwrite) register0 <= bus.pwdata;
  end
endmodule

package apb_uvm_pkg;
  import uvm_pkg::*;

  class apb_item extends uvm_sequence_item;
    rand bit write;
    rand bit [7:0] addr;
    rand bit [31:0] data;

    `uvm_object_utils(apb_item)

    function new(string name = "apb_item");
      super.new(name);
    endfunction
  endclass

  class apb_smoke_sequence extends uvm_sequence #(apb_item);
    `uvm_object_utils(apb_smoke_sequence)

    function new(string name = "apb_smoke_sequence");
      super.new(name);
    endfunction

    task body();
      apb_item item;
      item = apb_item::type_id::create("write_item");
      start_item(item);
      item.write = 1'b1;
      item.addr = 'h0;
      item.data = 32'hc001_cafe;
      finish_item(item);
    endtask
  endclass

  class apb_driver extends uvm_driver #(apb_item);
    `uvm_component_utils(apb_driver)
    virtual apb_if vif;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(virtual apb_if)::get(this, "", "vif", vif))
        uvm_report_fatal("NOVIF", "APB driver virtual interface was not configured");
    endfunction

    task run_phase(uvm_phase phase);
      apb_item item;
      vif.master_cb.psel <= 1'b0;
      vif.master_cb.penable <= 1'b0;
      forever begin
        seq_item_port.get_next_item(item);
        drive(item);
        seq_item_port.item_done();
      end
    endtask

    task drive(apb_item item);
      @(vif.master_cb);
      vif.master_cb.psel <= 1'b1;
      vif.master_cb.penable <= 1'b0;
      vif.master_cb.pwrite <= item.write;
      vif.master_cb.paddr <= item.addr;
      vif.master_cb.pwdata <= item.data;
      @(vif.master_cb);
      vif.master_cb.penable <= 1'b1;
      do @(vif.master_cb); while (!vif.master_cb.pready);
      if (!item.write) item.data = vif.master_cb.prdata;
      vif.master_cb.psel <= 1'b0;
      vif.master_cb.penable <= 1'b0;
    endtask
  endclass

  class apb_monitor extends uvm_component;
    `uvm_component_utils(apb_monitor)
    virtual apb_if vif;
    uvm_analysis_port #(apb_item) ap;

    function new(string name, uvm_component parent);
      super.new(name, parent);
      ap = new("ap", this);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(virtual apb_if)::get(this, "", "vif", vif))
        uvm_report_fatal("NOVIF", "APB monitor virtual interface was not configured");
    endfunction

    task run_phase(uvm_phase phase);
      forever begin
        apb_item item;
        @(vif.monitor_cb);
        if (vif.monitor_cb.psel && vif.monitor_cb.penable && vif.monitor_cb.pready) begin
          item = apb_item::type_id::create("observed_item");
          item.write = vif.monitor_cb.pwrite;
          item.addr = vif.monitor_cb.paddr;
          item.data = item.write ? vif.monitor_cb.pwdata : vif.monitor_cb.prdata;
          ap.write(item);
        end
      end
    endtask
  endclass

  class apb_adapter extends uvm_reg_adapter;
    `uvm_object_utils(apb_adapter)

    function new(string name = "apb_adapter");
      super.new(name);
      supports_byte_enable = 0;
      provides_responses = 0;
    endfunction

    virtual function uvm_sequence_item reg2bus(const ref uvm_reg_bus_op rw);
      apb_item item = apb_item::type_id::create("reg_item");
      item.write = (rw.kind == UVM_WRITE);
      item.addr = rw.addr[7:0];
      item.data = 32'(rw.data);
      return item;
    endfunction

    virtual function void bus2reg(uvm_sequence_item bus_item, ref uvm_reg_bus_op rw);
      apb_item item;
      if (!$cast(item, bus_item)) begin
        rw.status = UVM_NOT_OK;
        return;
      end
      rw.kind = item.write ? UVM_WRITE : UVM_READ;
      rw.addr = 64'(item.addr);
      rw.data = 64'(item.data);
      rw.status = UVM_IS_OK;
    endfunction
  endclass

  class apb_reg0 extends uvm_reg;
    `uvm_object_utils(apb_reg0)
    rand uvm_reg_field value;

    function new(string name = "apb_reg0");
      super.new(name, 32, UVM_NO_COVERAGE);
    endfunction

    virtual function void build();
      value = uvm_reg_field::type_id::create("value");
      value.configure(this, 32, 0, "RW", 0, 0, 1, 1, 0);
    endfunction
  endclass

  class apb_reg_block extends uvm_reg_block;
    `uvm_object_utils(apb_reg_block)
    rand apb_reg0 reg0;

    function new(string name = "apb_reg_block");
      super.new(name, UVM_NO_COVERAGE);
    endfunction

    virtual function void build();
      reg0 = apb_reg0::type_id::create("reg0");
      reg0.configure(this, null, "register0");
      reg0.build();
      default_map = create_map("default_map", 0, 4, UVM_LITTLE_ENDIAN);
      default_map.add_reg(reg0, 'h0, "RW");
      lock_model();
    endfunction
  endclass

  typedef uvm_sequencer #(apb_item) apb_sequencer;

  class apb_env extends uvm_env;
    `uvm_component_utils(apb_env)
    apb_sequencer sequencer;
    apb_driver driver;
    apb_monitor monitor;
    apb_adapter adapter;
    apb_reg_block model;
    uvm_reg_predictor #(apb_item) predictor;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      sequencer = apb_sequencer::type_id::create("sequencer", this);
      driver = apb_driver::type_id::create("driver", this);
      monitor = apb_monitor::type_id::create("monitor", this);
      predictor = uvm_reg_predictor #(apb_item)::type_id::create("predictor", this);
      adapter = apb_adapter::type_id::create("adapter");
      model = apb_reg_block::type_id::create("model");
      model.build();
    endfunction

    function void connect_phase(uvm_phase phase);
      super.connect_phase(phase);
      driver.seq_item_port.connect(sequencer.seq_item_export);
      model.default_map.set_sequencer(sequencer, adapter);
      model.default_map.set_auto_predict(0);
      predictor.map = model.default_map;
      predictor.adapter = adapter;
      monitor.ap.connect(predictor.bus_in);
    endfunction
  endclass

  class apb_test extends uvm_test;
    `uvm_component_utils(apb_test)
    apb_env env;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      env = apb_env::type_id::create("env", this);
    endfunction

    task run_phase(uvm_phase phase);
      apb_smoke_sequence seq;
      uvm_status_e status;
      uvm_reg_data_t mirrored;
      phase.raise_objection(this);
      seq = apb_smoke_sequence::type_id::create("seq");
      seq.start(env.sequencer);
      @(env.driver.vif.monitor_cb);
      env.model.reg0.mirror(status, UVM_CHECK, UVM_FRONTDOOR);
      mirrored = env.model.reg0.get_mirrored_value();
      if (status != UVM_IS_OK || mirrored != 64'h0000_0000_c001_cafe)
        uvm_report_fatal("RAL", $sformatf("mirror status=%s value=%08x", status.name(), mirrored));
      uvm_report_info("PASS", "UVM APB RAL TEST PASSED", UVM_LOW);
      phase.drop_objection(this);
    endtask
  endclass
endpackage

module t;
  import uvm_pkg::*;
  import apb_uvm_pkg::*;

  logic pclk;
  apb_if bus(pclk);
  apb_slave dut(bus);

  initial pclk = 1'b0;
  always #5 pclk = ~pclk;

  initial begin
    bus.presetn = 1'b0;
    repeat (2) @(posedge pclk);
    bus.presetn = 1'b1;
  end

  initial begin
    uvm_config_db #(virtual apb_if)::set(null, "*", "vif", bus);
    run_test("apb_test");
  end
endmodule
