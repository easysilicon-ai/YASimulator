// DESCRIPTION: Verilator: Verilog Test module
//
// Passing a real interface array as a class new() argument bound to a
// virtual interface array formal parameter. Exercises the cell dearrayer's
// orphan-VarRef fixup in V3Inst.
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0)
// verilog_format: on

interface AXI_BUS_DV;
  int value;
  modport source(output value);
endinterface

typedef virtual AXI_BUS_DV axi_bus_vif;

interface AXI_BUS_CONTAINER;
  AXI_BUS_DV buses[1:0] ();

  function axi_bus_vif get_bus(int index);
    case (index)
      0: get_bus = AXI_BUS_CONTAINER.buses[0];
      1: get_bus = AXI_BUS_CONTAINER.buses[1];
    endcase
  endfunction

  initial begin
    axi_bus_vif bus;
    buses[1].value = 32'd17;
    bus = get_bus(1);
    `checkh(bus.value, 32'd17);
  end
endinterface

module axi_bus_connector(AXI_BUS_DV.source bus);
  initial bus.value = 32'd23;
endmodule

package tb_axi_xbar_pkg;
  class axi_xbar_monitor #(
      parameter int unsigned NoMasters
  );
    int captured_count;
    function new(virtual AXI_BUS_DV axi_masters_vif[NoMasters-1:0]);
      captured_count = NoMasters;
    endfunction
  endclass
endpackage

module t;
  localparam int unsigned TbNumMasters = 32'd6;

  AXI_BUS_DV master_monitor_dv[TbNumMasters-1:0] ();
  AXI_BUS_CONTAINER container ();
  axi_bus_connector connector(container.buses[0]);

  initial begin
    static tb_axi_xbar_pkg::axi_xbar_monitor #(.NoMasters(TbNumMasters))
        monitor = new(master_monitor_dv);
    `checkh(monitor.captured_count, 32'd6);
    #1;
    `checkh(container.buses[0].value, 32'd23);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
