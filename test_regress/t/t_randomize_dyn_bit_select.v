// DESCRIPTION: Variable-index bit selects in solver constraints
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class SelectItem;
  rand bit [7:0] data;
  rand bit [2:0] index;
  constraint selected {index == 3; data[index] == 1'b1;}
endclass

module t;
  function automatic int disabled_out_of_range_select(bit [3:0] index, bit check);
    bit [12:0] local_data;
    return std::randomize(local_data) with {check -> local_data[index] == 1'b1;};
  endfunction

  initial begin
    bit [7:0] data;
    bit [2:0] index;
    int ok;
    automatic SelectItem item = new;

    ok = std::randomize(data, index) with {index == 3; data[index] == 1'b1;};
    `checkd(ok, 1)
    `checkd(index, 3)
    `checkd(data[3], 1)

    ok = item.randomize();
    `checkd(ok, 1)
    `checkd(item.index, 3)
    `checkd(item.data[3], 1)

    // The disabled branch still has to be valid SMT when the index is out of range.
    ok = disabled_out_of_range_select(4'd14, 1'b0);
    `checkd(ok, 1)

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
