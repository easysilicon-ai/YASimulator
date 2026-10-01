// DESCRIPTION: Verilator: Stable nested randomization across class inheritance
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== int'(expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, int'(expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

class Leaf;
  rand bit [7:0] value;
  constraint c_value { value == 8'h3c; }
endclass

class RegBase;
  rand bit [7:0] tag;
endclass

class Reg extends RegBase;
  rand Leaf leaf;

  function new();
    leaf = new;
  endfunction
endclass

class BlockBase;
  rand bit enable;
endclass

class Block extends BlockBase;
  rand Reg reg_item;

  function new();
    reg_item = new;
  endfunction
endclass

module t;
  initial begin
    Reg reg_obj;
    Block block_obj;
    RegBase reg_base;
    BlockBase block_base;
    int randomize_result;
    reg_obj = new;
    block_obj = new;
    reg_base = reg_obj;
    block_base = block_obj;
    repeat (8) begin
      randomize_result = reg_base.randomize();
      `checkd(randomize_result, 1)
      randomize_result = block_base.randomize();
      `checkd(randomize_result, 1)
      `checkd(reg_obj.leaf.value, 8'h3c)
      `checkd(block_obj.reg_item.leaf.value, 8'h3c)
    end
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
