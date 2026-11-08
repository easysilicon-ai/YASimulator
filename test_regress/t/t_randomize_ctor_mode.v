// DESCRIPTION: Verilator: Preserve mode settings across constructor inheritance
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Base;
  rand int src_id;
  rand int base_value;
  constraint base_rule { base_value == 23; }

  function new();
    src_id = 6;
    src_id.rand_mode(0);
    base_rule.constraint_mode(0);
  endfunction
endclass

class Derived extends Base;
  rand int child_value;
  rand int child_frozen;
  constraint child_rule { child_value == 17; }
  constraint child_disabled { child_frozen == 19; }

  function new();
    super.new();
    `checkh(src_id.rand_mode(), 0);
    `checkh(base_rule.constraint_mode(), 0);
    `checkh(child_value.rand_mode(), 1);
    `checkh(child_rule.constraint_mode(), 1);
    child_frozen = 9;
    child_frozen.rand_mode(0);
    child_disabled.constraint_mode(0);
  endfunction
endclass

class Grandchild extends Derived;
  rand int leaf_value;
  constraint leaf_rule { leaf_value == 31; }
endclass

class Sibling extends Base;
  rand int sibling_value;
  constraint sibling_rule { sibling_value == 47; }

  function new();
    super.new();
    src_id.rand_mode(1);
    base_rule.constraint_mode(1);
  endfunction
endclass

module t;
  Grandchild packet;
  Grandchild second;
  Sibling sibling;

  initial begin
    packet = new;
    second = new;
    sibling = new;
    `checkh(packet.src_id.rand_mode(), 0);
    `checkh(packet.base_rule.constraint_mode(), 0);
    `checkh(packet.child_frozen.rand_mode(), 0);
    `checkh(packet.child_disabled.constraint_mode(), 0);
    `checkh(packet.leaf_value.rand_mode(), 1);
    `checkh(packet.leaf_rule.constraint_mode(), 1);
    `checkh(sibling.src_id.rand_mode(), 1);
    `checkh(sibling.base_rule.constraint_mode(), 1);
    repeat (4) begin
      `checkh(packet.randomize(), 1);
      `checkh(packet.src_id, 6);
      `checkh(packet.child_frozen, 9);
      `checkh(packet.child_value, 17);
      `checkh(packet.leaf_value, 31);
      `checkh(sibling.randomize(), 1);
      `checkh(sibling.base_value, 23);
      `checkh(sibling.sibling_value, 47);
    end
    packet.src_id.rand_mode(1);
    packet.base_rule.constraint_mode(1);
    `checkh(second.src_id.rand_mode(), 0);
    `checkh(second.base_rule.constraint_mode(), 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
