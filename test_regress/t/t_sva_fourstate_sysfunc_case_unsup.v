// DESCRIPTION: Verilator: Impure four-state system functions in procedural case items
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int index_calls = 0;
  int bit_calls = 0;
  int control_calls = 0;
  int selector_calls = 0;
  int hits = 0;
  logic [3:0] value = 4'b10xz;

  function automatic int impure_index(input int index);
    ++index_calls;
    return index;
  endfunction

  function automatic bit impure_bit();
    ++bit_calls;
    return 1'b1;
  endfunction

  function automatic logic impure_control();
    ++control_calls;
    return 1'bx;
  endfunction

  function automatic logic impure_selector();
    ++selector_calls;
    return 1'b1;
  endfunction

  initial begin
    // Each item expression remains lazy, while its side-effecting operands are evaluated once
    // and shared by the ordinary value and independently derived X/Z mask.
    case (1'b1)
      $onehot(value[impure_index(0) +: 3]): hits |= 1;
    endcase
    case (1'b1)
      $onehot0(value[impure_index(0) +: 3]): hits |= 2;
    endcase
    case (1)
      $countones(value[impure_index(1) +: 3]): hits |= 4;
    endcase
    case (1)
      $countbits({impure_bit(), value[2:0]}, '1): hits |= 8;
    endcase
    case (1)
      $countbits(value, impure_control()): hits |= 16;
    endcase

    assert (hits == 30);
    assert (index_calls == 3);
    assert (bit_calls == 1);
    assert (control_calls == 1);

    // A later case item must not execute once an earlier item has matched.
    case (1'b1)
      1'b1: hits |= 32;
      $onehot(value[impure_index(1) +: 3]): $fatal(1, "unreachable case item matched");
    endcase
    assert (index_calls == 3);

    // Short-circuiting inside an item is preserved as well.
    case (1'b1)
      1'b0 && $onehot(value[impure_index(1) +: 3]):
        $fatal(1, "short-circuited case item matched");
      1'b1: hits |= 64;
    endcase
    assert (index_calls == 3);

    // The selector is still evaluated exactly once before item matching begins.
    case (impure_selector())
      1'b1: hits |= 128;
    endcase
    assert (selector_calls == 1);
    assert (hits == 254);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
