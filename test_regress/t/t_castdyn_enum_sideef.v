// DESCRIPTION: Verilator: Dynamic enum casts evaluate their source once
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

typedef enum {TEN = 10, ELEVEN = 11, SIXTEEN = 16} small_t;
typedef enum {NEGATIVE = -3, LARGE = 4099, LAST = 8197} sparse_t;
typedef enum bit [94:0] {WIDE = 95'h12345678_90abcdef_12345678} wide_t;

class Source;
  int calls = 0;
  small_t value = SIXTEEN;

  function int next_value();
    ++calls;
    return 9 + calls;
  endfunction

  function int get_value(input int wanted);
    ++calls;
    return wanted;
  endfunction

  function bit [94:0] get_wide(input bit valid_value);
    ++calls;
    return valid_value ? 95'h12345678_90abcdef_12345678 : 95'd0;
  endfunction

  function int cast_value();
    return $cast(value, next_value());
  endfunction
endclass

module t;
  int module_calls = 0;
  function automatic int module_value(input int wanted);
    ++module_calls;
    return wanted;
  endfunction

  initial begin
    Source src;
    small_t value;
    sparse_t sparse;
    wide_t wide_value;
    int ok;

    src = new;
    value = SIXTEEN;
    ok = $cast(value, src.next_value());
    `checkd(ok, 1);
    `checkd(value, TEN);
    `checkd(src.calls, 1);
    ok = $cast(value, src.next_value());
    `checkd(ok, 1);
    `checkd(value, ELEVEN);
    `checkd(src.calls, 2);
    ok = $cast(value, src.next_value());
    `checkd(ok, 0);
    `checkd(value, ELEVEN);
    `checkd(src.calls, 3);

    src.calls = 0;
    ok = src.cast_value();
    `checkd(ok, 1);
    `checkd(src.value, TEN);
    `checkd(src.calls, 1);

    // Both lookup-table forms must capture the source on success and failure.
    for (int i = 0; i < 8; ++i) begin
      src.calls = 0;
      sparse = LAST;
      ok = $cast(sparse, src.get_value(i - 4));
      `checkd(ok, i == 1 ? 1 : 0);
      `checkd(sparse, i == 1 ? NEGATIVE : LAST);
      `checkd(src.calls, 1);
      ok = $cast(sparse, src.get_value(4099));
      `checkd(ok, 1);
      `checkd(sparse, LARGE);
      `checkd(src.calls, 2);
    end

    // The saved source keeps its full type and width.
    src.calls = 0;
    ok = $cast(wide_value, src.get_wide(1));
    `checkd(ok, 1);
    `checkd(wide_value, WIDE);
    ok = $cast(wide_value, src.get_wide(0));
    `checkd(ok, 0);
    `checkd(wide_value, WIDE);
    `checkd(src.calls, 2);

    // Captures remain inside short-circuited operands and conditional branches.
    for (int i = 0; i < 4; ++i) begin
      src.calls = 0;
      value = SIXTEEN;
      ok = int'((i == 0) && ($cast(value, src.get_value(10)) != 0));
      `checkd(ok, i == 0 ? 1 : 0);
      `checkd(src.calls, i == 0 ? 1 : 0);
      ok = int'((i == 0) || ($cast(value, src.get_value(11)) != 0));
      `checkd(ok, 1);
      `checkd(src.calls, 1);
      ok = (i == 0) ? $cast(value, src.get_value(16)) : 0;
      `checkd(ok, i == 0 ? 1 : 0);
      `checkd(src.calls, i == 0 ? 2 : 1);
    end

    // Also exercise module functions, task-form casts, and loop conditions.
    for (int i = 9; i < 18; ++i) begin
      module_calls = 0;
      value = SIXTEEN;
      ok = $cast(value, module_value(i));
      `checkd(ok, (i == 10 || i == 11 || i == 16) ? 1 : 0);
      `checkd(module_calls, 1);
    end
    src.calls = 0;
    $cast(value, src.next_value());
    `checkd(value, TEN);
    `checkd(src.calls, 1);
    src.calls = 0;
    while ($cast(value, src.next_value()) != 0) begin
      `checkd(value, src.calls + 9);
    end
    `checkd(src.calls, 3);
    `checkd(value, ELEVEN);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
