// DESCRIPTION: Verilator: Library include prefix lookup
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package emit_library_pkg;
  class item #(int ID = 0);
    function int value();
      return ID;
    endfunction
  endclass
endpackage
