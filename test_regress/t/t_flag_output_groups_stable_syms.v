// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package pkg;
  class Item;
    int value = 7;
  endclass
  class Holder;
    // Static class handle: the class package constructor needs Item complete
    static Item s_item;
    static function int get();
      if (s_item == null) s_item = new;
      return s_item.value;
    endfunction
  endclass
endpackage

module t;
  initial begin
    if (pkg::Holder::get() != 7) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
