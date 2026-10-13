// DESCRIPTION: Verilator: Separate stable library output groups library
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package stable_lib_pkg;
  `include "t_flag_output_groups_library_lib_class.svh"

  typedef enum logic [1:0] {
    STABLE_RAND_ZERO,
    STABLE_RAND_ONE,
    STABLE_RAND_TWO
  } StableRandEnum;

  class StableRandEnumOwner;
    rand StableRandEnum value;
  endclass

  export "DPI-C" function stable_library_dpi_export;
  function void stable_library_dpi_export;
  endfunction

  virtual class StableBase;
    pure virtual function int value;
  endclass

  class StableProcessBase;
    bit ready;

    virtual task callback;
    endtask

    task call_callback;
      callback();
    endtask

    task wait_until_ready;
      @(ready == 1'b1);
    endtask
  endclass

  class StableVeryWide;
    localparam bit [4095:0] MASK = {128{32'h5a96_c33c}};
    bit [4095:0] value;

    function logic [4095:0] string_to_bits(string text);
      $swrite(string_to_bits, "%0s", text);
    endfunction

    function bit differs(bit [4095:0] other);
      return (value & MASK) != other || string_to_bits("") != '0;
    endfunction
  endclass

  class StableItem #(
      int N = 0
  ) extends StableBase;
    function int value;
      return N;
    endfunction

    task delayed_check(string message, string filename = "library");
      fork
        begin
          #1;
          if (message == "" || filename == "") $stop;
        end
      join
    endtask
  endclass

  class StableParam #(
      int N = 0
  );
    function int value;
      return N;
    endfunction
  endclass

  // This specialization is required by library code itself and must remain in the reusable
  // package.  A different specialization requested only by the project must not perturb it.
  class StableIntrinsicOwner;
    StableParam#(97) item;
    mailbox #(StableParam#(97)) items;

    function logic [4095:0] get_wide;
      return 'x;
    endfunction

    function bit cast_wide;
      return bit'(get_wide());
    endfunction
  endclass

  class StableTyped #(
      type T = int
  );
    T item;

    function new(T value);
      item = value;
    endfunction
  endclass

  class StableWrapper #(
      type T = int
  );
    StableTyped#(T) wrapped;

    function new(T value);
      wrapped = new(value);
    endfunction
  endclass
endpackage
