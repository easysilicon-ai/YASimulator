// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2020 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package Pkg;
  typedef enum {ENUMP_VAL = 33} enump_t;
endpackage

package ForwardPkg;
  typedef class ForwardDerivedCls;

  function automatic int get_inherited_enum();
    return ForwardDerivedCls::FORWARD_ENUM_VAL;
  endfunction

  class ForwardBaseCls;
    typedef enum {FORWARD_ENUM_VAL = 55} forward_enum_t;
  endclass

  class ForwardDerivedCls extends ForwardBaseCls;
  endclass
endpackage

module t;
  class Cls;
    int imembera;
    int imemberb;
    typedef enum {ENUM_VAL = 22} enum_t;
  endclass : Cls

  class BaseCls;
    typedef enum {INHERITED_ENUM_VAL = 44} inherited_enum_t;
  endclass

  class MiddleCls extends BaseCls;
  endclass

  class DerivedCls extends MiddleCls;
  endclass

  Cls c;
  Cls d;

  Cls::enum_t e;

  initial begin
    // Alternate between two versions to make sure we don't
    // constant propagate between them.
    c = new;
    d = new;
    e = Cls::ENUM_VAL;
    c.imembera = 10;
    d.imembera = 11;
    c.imemberb = 20;
    d.imemberb = 21;
    if (c.imembera != 10) $stop;
    if (d.imembera != 11) $stop;
    if (c.imemberb != 20) $stop;
    if (d.imemberb != 21) $stop;
    if (Pkg::ENUMP_VAL != 33) $stop;
    if (Cls::ENUM_VAL != 22) $stop;
    if (c.ENUM_VAL != 22) $stop;
    if (e != Cls::ENUM_VAL) $stop;
    if (e != 22) $stop;
    if (DerivedCls::INHERITED_ENUM_VAL != 44) $stop;
    if (ForwardPkg::get_inherited_enum() != 55) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
