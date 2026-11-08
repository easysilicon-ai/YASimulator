// DESCRIPTION: Verilator: Interface methods return the nested virtual interface return types
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface zz_leaf_if;
  int value;
endinterface

typedef virtual zz_leaf_if leaf_vif_t;

interface child_if;
  zz_leaf_if leaf();
endinterface

interface aa_parent_if;
  child_if child();
  function leaf_vif_t echo_leaf(leaf_vif_t leaf);
    return leaf;
  endfunction
endinterface

module t;
  aa_parent_if first();
  aa_parent_if second();
  virtual aa_parent_if vif;
  leaf_vif_t leaf;

  initial begin
    first.child.leaf.value = 11;
    second.child.leaf.value = 22;
    vif = first;
    leaf = vif.echo_leaf(first.child.leaf);
    `checkh(leaf.value, 11);
    leaf = vif.echo_leaf(second.child.leaf);
    `checkh(leaf.value, 22);
    leaf = vif.echo_leaf(null);
    `checkh(leaf == null, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
