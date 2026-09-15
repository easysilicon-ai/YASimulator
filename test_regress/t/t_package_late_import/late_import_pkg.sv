// DESCRIPTION: Verilator: Package loaded through an include search path
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package late_import_pkg;
  typedef logic [31:0] late_word_t;

  class late_import_class;
    function late_word_t get_value();
      return 32'h1234_abcd;
    endfunction
  endclass
endpackage
