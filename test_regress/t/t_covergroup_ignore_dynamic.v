// DESCRIPTION: Verilator: Explicit coverage bins retain dynamic and wide exclusions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class monitor;
  int addr_width;
  logic [94:0] value;

  covergroup cg;
    // An exclusion may precede or follow explicit regular bins.
    before_bins: coverpoint value {
      ignore_bins dynamic_value = {(95'd2 ** addr_width)-1};
      bins low = {1};
      bins high = {2};
      ignore_bins dynamic_range = {[(95'd1 << addr_width) : (95'd1 << addr_width)+1]};
      ignore_bins wide_value = {95'h12345678_90abcdef_12345678};
      illegal_bins unreachable = {95'h12345678_90abcdef_12345679};
    }
    after_bins: coverpoint value {
      bins low = {1};
      bins high = {2};
      ignore_bins dynamic_value = {(95'd2 ** addr_width)-1};
    }
  endgroup

  function new(int width);
    addr_width = width;
    cg = new;
  endfunction
endclass

module t;
  initial begin
    monitor mon;
    mon = new(7);
    mon.addr_width = 9;  // Bin expressions keep their construction-time values.
    mon.value = 127;
    mon.cg.sample();
    mon.value = 128;
    mon.cg.sample();
    mon.value = 129;
    mon.cg.sample();
    mon.value = 95'h12345678_90abcdef_12345678;
    mon.cg.sample();
    mon.value = 511;  // Must not hit the frozen dynamic_value bin.
    mon.cg.sample();
    `checkr(mon.cg.get_inst_coverage(), 0.0);
    for (int i = 0; i < 3; ++i) begin
      mon.value = 1;
      mon.cg.sample();
      `checkr(mon.cg.get_inst_coverage(), i == 0 ? 50.0 : 100.0);
      mon.value = 2;
      mon.cg.sample();
      `checkr(mon.cg.get_inst_coverage(), 100.0);
    end
`ifdef TEST_FOURSTATE
    mon.value = 'x;
    mon.cg.sample();
    mon.value = 'z;
    mon.cg.sample();
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
