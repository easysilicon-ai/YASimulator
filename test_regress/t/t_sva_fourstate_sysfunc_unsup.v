// DESCRIPTION: Verilator: Impure four-state system-function arguments in wait conditions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int index_hot_calls = 0;
  int index_hot0_calls = 0;
  int index_ones_calls = 0;
  int bit_calls = 0;
  logic [3:0] value_hot = 4'bxxxx;
  logic [3:0] value_hot0 = 4'bx110;
  logic [3:0] value_ones = 4'bxxxx;
  logic [2:0] value_bits = 3'bxxx;
  bit [3:0] done = 0;

  function automatic int index_hot();
    ++index_hot_calls;
    return 0;
  endfunction

  function automatic int index_hot0();
    ++index_hot0_calls;
    return 0;
  endfunction

  function automatic int index_ones();
    ++index_ones_calls;
    return 0;
  endfunction

  function automatic bit impure_bit();
    ++bit_calls;
    return 1'b1;
  endfunction

  initial begin
    wait ($onehot(value_hot[index_hot() +: 3]));
    done[0] = 1;
  end

  initial begin
    wait ($onehot0(value_hot0[index_hot0() +: 3]));
    done[1] = 1;
  end

  initial begin
    wait ($countones(value_ones[index_ones() +: 3]) == 1);
    done[2] = 1;
  end

  initial begin
    wait ($countbits({impure_bit(), value_bits}, '1) == 2);
    done[3] = 1;
  end

  initial begin
    #1;
    value_hot = 4'b0100;
    value_hot0 = 4'b0000;
    value_ones = 4'b0010;
    value_bits = 3'b001;
    #1;
    if (done != 4'b1111) $stop;
    // The dynamic index/control is shared by the ordinary value and its X/Z mask within each
    // evaluation.  Wait lowering evaluates each condition twice on entry and twice on its source
    // update; deriving a separate mask must not double those four calls again.
    if (index_hot_calls != 4) $stop;
    if (index_hot0_calls != 4) $stop;
    if (index_ones_calls != 4) $stop;
    if (bit_calls != 4) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
