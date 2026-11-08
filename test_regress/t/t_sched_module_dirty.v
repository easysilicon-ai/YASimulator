// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`ifdef TEST_IFACE_SHADOW
// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on
interface DirtyShadowIface #(parameter int WIDTH = 65);
  logic [WIDTH-1:0] value3;
  logic [WIDTH-1:0] total;
  always_comb total = value3 ^ WIDTH'(31'h5a5);
endinterface
class IfaceShadow #(parameter int WIDTH = 65);
  virtual DirtyShadowIface #(WIDTH) vif;
  function void update(input logic [WIDTH-1:0] value);
    vif.value3 = value;
  endfunction
endclass
`endif

`ifdef TEST_CLASS_SHADOW
class Shadow;
  logic [31:0] value3;
  function void update();
    value3 = $urandom;
  endfunction
endclass
`endif

`ifdef TEST_CTOR_WRITER
class RawWriter;
`systemc_ctor
  vlSymsp->TOP.t__DOT__value3 ^= 0xffU;
`verilog
endclass
`endif

`ifdef TEST_HIERARCHY
module t;
  timeunit 1ns;
  timeprecision 1ps;
  dirty_child child();
endmodule

module dirty_child;
  /* verilator no_inline_module */
`else
module t;
`endif
  timeunit 1ns;
  timeprecision 1ps;
  logic [31:0] value0;
  logic [31:0] value1;
  logic [31:0] value2;
`ifdef TEST_OPAQUE_C
  typedef bit [31:0] value3_t;
`else
  typedef logic [31:0] value3_t;
`endif
  value3_t value3;
`ifdef TEST_CTOR_WRITER
  RawWriter raw_writer;
`endif
  logic [31:0] value4;
  logic [31:0] value5;
  logic [31:0] value6;
  logic [31:0] value7;
  logic [31:0] value8;
  logic [31:0] value9;
  logic [31:0] value10;
  logic [31:0] value11;
  logic [31:0] value12;
  logic [31:0] value13;
  logic [31:0] value14;
  logic [31:0] value15;
  logic [31:0] total;
  logic [31:0] stimulus;
  logic [31:0] expected;
  int changes = 0;
`ifdef TEST_IFACE_SHADOW
  DirtyShadowIface shadow_if();
  DirtyShadowIface other_if();
  IfaceShadow iface_shadow;
  bit [64:0] shadow_expected;
  logic [64:0] alias_a_expected;
  logic [64:0] alias_b_expected;
  logic [64:0] alias_next;
  DirtyShadowIface #(.WIDTH(31)) narrow_a();
  DirtyShadowIface #(.WIDTH(31)) narrow_b();
  IfaceShadow #(.WIDTH(31)) narrow_writer;
  logic [30:0] narrow_a_expected;
  logic [30:0] narrow_b_expected;
  logic [30:0] narrow_next;
`endif
`ifdef TEST_CLASS_SHADOW
  Shadow shadow;
`endif
`ifdef TEST_PROCESS
  process self_process;
  process worker_process;
`endif

  always_comb total = value0 ^ value1 ^ value2 ^ value3 ^ value4 ^ value5 ^ value6 ^ value7 ^ value8 ^ value9 ^ value10 ^ value11 ^ value12 ^ value13 ^ value14 ^ value15;
  always @(total) ++changes;

`ifdef TEST_REF_WRITER
  task automatic set_value(ref logic [31:0] target, input logic [31:0] value);
    // verilator no_inline_task
    target = value;
  endtask
`endif

  initial begin
`ifdef TEST_IFACE_SHADOW
    iface_shadow = new;
    narrow_writer = new;
    iface_shadow.vif = shadow_if;
`endif
`ifdef TEST_PROCESS
    string rng_state;
    self_process = process::self();
    rng_state = self_process.get_randstate();
    self_process.set_randstate(rng_state);
    if (self_process.status() != process::RUNNING) $stop;
`endif
`ifdef TEST_CLASS_SHADOW
    shadow = new;
`endif
    for (int round = 0; round < 3; ++round) begin
`ifdef TEST_IFACE_SHADOW
      shadow_expected = 65'($urandom);
      iface_shadow.update(shadow_expected);
`endif
`ifdef TEST_CLASS_SHADOW
      shadow.update();
`endif
      stimulus = $urandom;
      expected = '0;
      for (int i = 0; i < 16; ++i) expected ^= stimulus + 32'(i);
      value0 = stimulus + 32'd0;
      value1 = stimulus + 32'd1;
      value2 = stimulus + 32'd2;
      value3 = value3_t'(stimulus + 32'd3);
      value4 = stimulus + 32'd4;
      value5 = stimulus + 32'd5;
      value6 = stimulus + 32'd6;
      value7 = stimulus + 32'd7;
      value8 = stimulus + 32'd8;
      value9 = stimulus + 32'd9;
      value10 = stimulus + 32'd10;
      value11 = stimulus + 32'd11;
      value12 = stimulus + 32'd12;
      value13 = stimulus + 32'd13;
      value14 = stimulus + 32'd14;
      value15 = stimulus + 32'd15;
      #1;
      if (total !== expected) $stop;
`ifdef TEST_IFACE_SHADOW
      `checkh(shadow_if.value3, shadow_expected);
`endif
`ifdef TEST_TWO_STATE
      value3 = ~value3;
      expected ^= 32'hffffffff;
      #1;
      if (total !== expected) $stop;
      expected ^= 32'hffffffff;
`else
      value3 = 'x;
      #1;
      if (total !== 32'bx) $stop;
`endif
`ifdef TEST_REF_WRITER
      set_value(value3, stimulus + 32'd3);
`else
`ifdef TEST_NBA_WRITE
      value3 <= value3_t'(stimulus + 32'd3);
`else
      value3 = value3_t'(stimulus + 32'd3);
`endif
`endif
      #1;
      if (total !== expected) $stop;
`ifdef TEST_PART_WRITE
      value3[7:0] = ~value3[7:0];
      expected ^= 32'hff;
      #1;
      if (total !== expected) $stop;
`endif
      // Idle time must clear new value-change bits while preserving pending bits.
      #3;
      if (total !== expected) $stop;
`ifdef TEST_OPAQUE_C
`ifdef TEST_CTOR_WRITER
      raw_writer = new;
`else
`ifdef VERILATOR
      $c(value3, " ^= 0xffU;");
`endif
`endif
      expected ^= 32'hff;
      #1;
      if (total !== expected) $stop;
`endif
    end
    if (changes < 6) $stop;
`ifdef TEST_PROCESS
    fork
      begin
        worker_process = process::self();
        worker_process.suspend();
        value3 = value3 ^ 32'hff;
      end
    join_none
    #1;
    if (worker_process.status() != process::SUSPENDED) $stop;
    expected ^= 32'hff;
    worker_process.resume();
    #1;
    if (total !== expected) $stop;
    worker_process.await();
    if (worker_process.status() != process::FINISHED) $stop;
    worker_process.kill();
`endif
`ifdef TEST_IFACE_SHADOW
    // Preserve true same-type aliases while the ordinary dirty word is enabled.
    narrow_a_expected = 31'd13;
    narrow_b_expected = 31'd17;
    narrow_a.value3 = narrow_a_expected;
    narrow_b.value3 = narrow_b_expected;
    alias_a_expected = 65'd7;
    alias_b_expected = 65'd11;
    shadow_if.value3 = alias_a_expected;
    other_if.value3 = alias_b_expected;
    #1;
    for (int round = 0; round < 12; ++round) begin
      alias_next = {1'($urandom), $urandom, $urandom};
      if (round == 4 || round == 5) alias_next = 'x;
      if (round[0]) begin
        iface_shadow.vif = shadow_if;
        alias_a_expected = alias_next;
      end else begin
        iface_shadow.vif = other_if;
        alias_b_expected = alias_next;
      end
      iface_shadow.update(alias_next);
      narrow_next = 31'($urandom);
      if (round == 2 || round == 3) narrow_next = 'x;
      if ((round % 3) != 0) begin
        narrow_writer.vif = narrow_a;
        narrow_a_expected = narrow_next;
      end else begin
        narrow_writer.vif = narrow_b;
        narrow_b_expected = narrow_next;
      end
      narrow_writer.update(narrow_next);
      #1;
      `checkh(shadow_if.total, alias_a_expected ^ 65'h5a5);
      `checkh(other_if.total, alias_b_expected ^ 65'h5a5);
      `checkh(narrow_a.total, narrow_a_expected ^ 31'h5a5);
      `checkh(narrow_b.total, narrow_b_expected ^ 31'h5a5);
    end
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
