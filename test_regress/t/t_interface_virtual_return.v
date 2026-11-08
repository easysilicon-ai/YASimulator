// DESCRIPTION: Verilator: Interface methods return the receiving instance's child
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface leaf_if;
  logic [31:0] value;
endinterface

interface child_if;
  int value;
  leaf_if leaf();
endinterface

typedef virtual child_if child_vif_t;

interface parent_if;
  child_if children[2]();

  function child_vif_t get_child(int index);
    case (index)
      0: return parent_if.children[0];
      1: return parent_if.children[1];
      default: return null;
    endcase
  endfunction

  function logic [31:0] get_leaf_value(int index);
    case (index)
      0: return parent_if.children[0].leaf.value;
      1: return parent_if.children[1].leaf.value;
      default: return -1;
    endcase
  endfunction

  task set_leaf_value(int index, logic [31:0] value);
    case (index)
      0: parent_if.children[0].leaf.value = value;
      1: parent_if.children[1].leaf.value = value;
    endcase
  endtask
endinterface

class Driver;
  virtual parent_if vif;

  function child_vif_t get_child(int index);
    return vif.get_child(index);
  endfunction
endclass

module t;
  parent_if first();
  parent_if second();
  parent_if third();
  Driver driver;
  child_vif_t child;

  initial begin
    first.children[0].value = 11;
    first.children[1].value = 12;
    second.children[0].value = 21;
    second.children[1].value = 22;
    third.children[0].value = 31;
    third.children[1].value = 32;
    first.children[0].leaf.value = 111;
    second.children[0].leaf.value = 211;
    third.children[0].leaf.value = 311;
    driver = new;
    driver.vif = first;
    child = driver.get_child(0);
    `checkh(child.value, 11);
    child.value = 101;
    driver.vif = second;
    child = driver.get_child(1);
    `checkh(child.value, 22);
    driver.vif = third;
    child = driver.get_child(0);
    `checkh(child.value, 31);
    `checkh(first.children[0].value, 101);
    `checkh(second.children[0].value, 21);
    `checkh(third.children[0].value, 31);
    driver.vif = first;
    `checkh(driver.vif.get_leaf_value(0), 111);
    driver.vif = second;
    `checkh(driver.vif.get_leaf_value(0), 211);
    driver.vif.set_leaf_value(0, 212);
    `checkh(second.children[0].leaf.value, 212);
    `checkh(first.children[0].leaf.value, 111);
    `checkh(third.children[0].leaf.value, 311);
`ifdef TEST_FOURSTATE
    driver.vif.set_leaf_value(0, 32'hxz10);
    `checkh(driver.vif.get_leaf_value(0), 32'hxz10);
    `checkh(second.children[0].leaf.value, 32'hxz10);
    `checkh(first.children[0].leaf.value, 111);
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
