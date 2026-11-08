// DESCRIPTION: Verilator: Package construction and cleanup
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package cleanup_pkg;
  class item;
    string value;
    function new;
      value = "initial";
    endfunction
  endclass
  item value;
endpackage

module t;
  initial begin
    cleanup_pkg::value = new;
    cleanup_pkg::value.value = "updated";
    if (cleanup_pkg::value.value != "updated") $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
