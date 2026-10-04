// DESCRIPTION: Verilator: Keep virtual-interface scheduling stable across unrelated edits
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class perturbation;
`ifdef LONG_MESSAGE
  static string message = "an unrelated message whose changed length must not reorder generated code";
`else
  static string message = "an unrelated message";
`endif
endclass

`ifdef REVERSE_IFACE_ORDER
interface z_if;
  logic source;
  wire alias_out /* verilator public_flat */ = source;
endinterface

interface a_if;
  logic source;
  wire alias_out /* verilator public_flat */ = source;
endinterface
`else
interface a_if;
  logic source;
  wire alias_out /* verilator public_flat */ = source;
endinterface

interface z_if;
  logic source;
  wire alias_out /* verilator public_flat */ = source;
endinterface
`endif

interface alias_if;
  logic source_00;
  wire alias_00 /* verilator public_flat */ = source_00;
  logic source_01;
  wire alias_01 /* verilator public_flat */ = source_01;
  logic source_02;
  wire alias_02 /* verilator public_flat */ = source_02;
  logic source_03;
  wire alias_03 /* verilator public_flat */ = source_03;
  logic source_04;
  wire alias_04 /* verilator public_flat */ = source_04;
  logic source_05;
  wire alias_05 /* verilator public_flat */ = source_05;
  logic source_06;
  wire alias_06 /* verilator public_flat */ = source_06;
  logic source_07;
  wire alias_07 /* verilator public_flat */ = source_07;
endinterface

module t;
  alias_if intf ();
  a_if a_intf ();
  z_if z_intf ();
  virtual alias_if vif = intf;
  virtual a_if a_vif = a_intf;
  virtual z_if z_vif = z_intf;

  initial begin
    a_vif.source = 1'b0;
    z_vif.source = 1'b0;
    vif.source_00 = 1'b0;
    vif.source_01 = 1'b0;
    vif.source_02 = 1'b0;
    vif.source_03 = 1'b0;
    vif.source_04 = 1'b0;
    vif.source_05 = 1'b0;
    vif.source_06 = 1'b0;
    vif.source_07 = 1'b0;
  end
endmodule
