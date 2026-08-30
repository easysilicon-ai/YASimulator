// DESCRIPTION: Verilator: UVM class randomization with a small literal inside set
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

import uvm_pkg::*;

class axi_lite_item extends uvm_sequence_item;
  rand bit [31:0] addr;
  rand bit [31:0] wdata;
  bit [31:0] rdata;
  rand bit is_write;
  rand bit [3:0] wstrb;
  bit [1:0] resp;

  constraint addr_c {
    addr inside {32'h0000_0000, 32'h0000_0004, 32'h0000_0008,
                 32'h0000_000c, 32'h0000_0010};
  }

  `uvm_object_utils_begin(axi_lite_item)
    `uvm_field_int(addr, UVM_ALL_ON)
    `uvm_field_int(wdata, UVM_ALL_ON)
    `uvm_field_int(rdata, UVM_ALL_ON)
    `uvm_field_int(is_write, UVM_ALL_ON)
    `uvm_field_int(wstrb, UVM_ALL_ON)
    `uvm_field_int(resp, UVM_ALL_ON)
  `uvm_object_utils_end

  function new(string name = "axi_lite_item");
    super.new(name);
  endfunction
endclass

module t;
  initial begin
    axi_lite_item item;
    bit [4:0] seen;
    repeat (100) begin
      item = new;
      if (!item.randomize()) $stop;
      case (item.addr)
        32'h0:  seen[0] = 1'b1;
        32'h4:  seen[1] = 1'b1;
        32'h8:  seen[2] = 1'b1;
        32'hc:  seen[3] = 1'b1;
        32'h10: seen[4] = 1'b1;
        default: $stop;
      endcase
    end
    if (seen != 5'h1f) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
