// DESCRIPTION: Verilator: Covergroup options in nested class construction
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package pkg;
  typedef class Leaf;

  class Root;
    Leaf child;
    function new();
      child = new;
    endfunction
  endclass

  class Leaf;
    bit value;
    covergroup coverage;
      option.per_instance = 1;
      type_option.merge_instances = 1;
      cp: coverpoint value { bins zero = {0}; bins one = {1}; }
    endgroup
    function new();
      coverage = new;
    endfunction
  endclass
endpackage

module t;
  import pkg::*;
  Root root;
  initial begin
    root = new;
    root.child.coverage.sample();
    if (root.child.coverage.get_inst_coverage() != 50.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
