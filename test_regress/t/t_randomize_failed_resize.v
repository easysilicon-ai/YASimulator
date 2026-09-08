// DESCRIPTION: Verilator: Failed size/element solving must preserve random state
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, (expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

class Sized;
  rand bit [7:0] data[];
  rand bit [7:0] scalar = 55;
  rand bit [7:0] stamp;
  static rand bit [7:0] shared_value = 66;
  randc bit [1:0] cycle;
  int pre_calls, post_calls;
  bit fail_elements = 1;
  constraint c {
    data.size() == 2;
    foreach (data[i]) {
      data[i] == 7;
      if (fail_elements) data[i] == 8;
    }
    scalar == 42;
    shared_value == 43;
  }
  function void pre_randomize();
    pre_calls++;
    stamp = 91;
  endfunction
  function void post_randomize();
    post_calls++;
  endfunction
endclass

class InlineSized;
  rand bit [7:0] data[];
  rand bit [7:0] scalar = 55;
  int post_calls;
  function void post_randomize();
    post_calls++;
  endfunction
endclass

class SizeOnly;
  rand bit [7:0] data[] = '{11, 12, 13};
  rand bit [7:0] value = 55;
  bit fail_value = 1;
  constraint c {
    data.size() == 2;
    value == 42;
    if (fail_value) value == 43;
  }
endclass

module t;
  Sized obj;
  InlineSized inl;
  SizeOnly size_only;
  initial begin
    int randomize_result;
    size_only = new;
    randomize_result = size_only.randomize();
    `checkd(randomize_result, 0)
    `checkd((size_only.data.size() != 3 || size_only.value != 55), 0)
    foreach (size_only.data[i]) `checkd((size_only.data[i] != 8'(11 + i)), 0)
    size_only.fail_value = 0;
    randomize_result = size_only.randomize();
    `checkd(randomize_result, 1)
    `checkd((size_only.data.size() != 2 || size_only.value != 42), 0)
    obj = new;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 0)
    `checkd((obj.data.size() != 0 || obj.scalar != 55 || obj.shared_value != 66), 0)
    `checkd((obj.stamp != 91 || obj.pre_calls != 1 || obj.post_calls != 0), 0)
    obj.data = '{11, 12, 13};
    randomize_result = obj.randomize();
    `checkd(randomize_result, 0)
    `checkd((obj.data.size() != 3 || obj.data[0] != 11 || obj.data[1] != 12
        || obj.data[2] != 13 || obj.scalar != 55 || obj.shared_value != 66), 0)
    `checkd((obj.pre_calls != 2 || obj.post_calls != 0), 0)
    obj.fail_elements = 0;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 1)
    `checkd((obj.data.size() != 2 || obj.data[0] != 7 || obj.data[1] != 7
        || obj.scalar != 42 || obj.shared_value != 43 || obj.post_calls != 1), 0)

    obj = new;
    repeat (8) begin
      bit [3:0] seen;
      seen = '0;
      repeat (4) begin
        bit [1:0] saved_cycle;
        saved_cycle = obj.cycle;
        obj.fail_elements = 1;
        randomize_result = obj.randomize();
        `checkd(randomize_result, 0)
        `checkd(obj.cycle, int'(saved_cycle))
        obj.fail_elements = 0;
        randomize_result = obj.randomize();
        `checkd(randomize_result, 1)
        `checkd((seen[obj.cycle]), 0)
        seen[obj.cycle] = 1;
      end
      `checkd((seen != 4'b1111), 0)
    end

    inl = new;
    randomize_result = inl.randomize() with {
      data.size() == 2;
      scalar == 42;
      foreach (data[i]) { data[i] == 0; data[i] == 1; }
    };
    `checkd(randomize_result, 0)
    `checkd((inl.data.size() != 0 || inl.scalar != 55 || inl.post_calls != 0), 0)
    randomize_result = inl.randomize() with {
      data.size() == 3;
      scalar == 42;
      foreach (data[i]) data[i] == 9;
    };
    `checkd(randomize_result, 1)
    `checkd((inl.data.size() != 3 || inl.scalar != 42 || inl.post_calls != 1), 0)
    foreach (inl.data[i]) `checkd((inl.data[i] != 9), 0)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
