// DESCRIPTION: Verilator: Coverpoint labels do not shadow enclosing class members
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv, expv) do if ((gotv) != (expv)) begin \
  $write("%%Error: %s:%0d: got=%f exp=%f\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

class field_value;
  bit [3:0] value;
endclass

class register_value;
  field_value F1;

  function new;
    F1 = new;
  endfunction
endclass

class monitor;
  field_value F1;
  register_value Ra;
  bit [3:0] sequence_value;

  covergroup sequence_cg;
    sequence_value: coverpoint this.sequence_value {
      bins zero = {0};
      bins nonzero = {[1 : 15]};
    }
  endgroup

  covergroup field_cg;
    F1: coverpoint F1.value[3:0] {
      bins zero = {0};
      bins nonzero = {[1 : 15]};
    }
  endgroup

  covergroup register_cg;
    Ra: coverpoint Ra.F1.value[3:0] {
      bins zero = {0};
      bins nonzero = {[1 : 15]};
    }
  endgroup

  function new;
    F1 = new;
    Ra = new;
    field_cg = new;
    register_cg = new;
    sequence_cg = new;
  endfunction

  function void sample(bit [3:0] field_sample, bit [3:0] register_sample);
    F1.value = field_sample;
    Ra.F1.value = register_sample;
    sequence_value = field_sample;
    field_cg.sample();
    register_cg.sample();
    sequence_cg.sample();
  endfunction
endclass

module t;
  monitor mon;

  initial begin
    mon = new;
    mon.sample(0, 1);
    `checkr(mon.field_cg.get_inst_coverage(), 50.0);
    `checkr(mon.register_cg.get_inst_coverage(), 50.0);
    `checkr(mon.sequence_cg.get_inst_coverage(), 50.0);
    mon.sample(2, 0);
    `checkr(mon.field_cg.get_inst_coverage(), 100.0);
    `checkr(mon.register_cg.get_inst_coverage(), 100.0);
    `checkr(mon.sequence_cg.get_inst_coverage(), 100.0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
