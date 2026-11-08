// DESCRIPTION: Verilator: Inherited embedded covergroups in separate C++ files
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class base_monitor;
  bit value;
  covergroup status;
    cp: coverpoint value;
  endgroup
  function new;
    status = new;
  endfunction
endclass

class derived_monitor extends base_monitor;
  bit another;
  covergroup status;
    cp: coverpoint another;
  endgroup
  function new;
    status = new;
  endfunction
endclass

module t;
  derived_monitor source;
  derived_monitor copied;
  base_monitor base_view;
  initial begin
    source = new;
    source.value = 1;
    source.another = 0;
    source.status.sample();
    copied = new source;
    base_view = copied;
    if (copied.status != null || base_view.status != null) $stop;
    if (source.status == null) $stop;
    source.another = 1;
    source.status.sample();
    if (source.status.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
