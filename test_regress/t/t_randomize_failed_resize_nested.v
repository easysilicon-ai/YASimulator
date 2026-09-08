// DESCRIPTION: Verilator: Rollback preserves nested object identities and static fields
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

class Leaf;
  rand bit [7:0] value = 11;
  static rand bit [7:0] shared_value = 12;
  rand bit [7:0] stamp;
  int posts;
  function void pre_randomize(); stamp = 91; endfunction
  function void post_randomize(); posts++; endfunction
endclass

class Base;
  rand bit [7:0] data[];
  rand Leaf left, right;
  bit fail_elements = 1;
  int posts;
  function new();
    left = new;
    right = left;
  endfunction
  constraint c {
    data.size() == 2;
    foreach (data[i]) {
      data[i] == 7;
      if (fail_elements) data[i] == 8;
    }
    left.value == 42;
    right.value == 42;
    left.shared_value == 43;
  }
  function void post_randomize(); posts++; endfunction
endclass

class Derived extends Base;
  rand bit [7:0] extra = 14;
  constraint d { extra == 44; }
endclass

class Aggregate;
  typedef struct { Leaf item; Leaf items[1]; int marker; } Record;
  rand Record records[];
  rand byte data[];
  int target_size = 1;
  bit fail_elements = 1;
  constraint c {
    records.size() == target_size;
    data.size() == 2;
    foreach (data[i]) {
      data[i] == 7;
      if (fail_elements) data[i] == 8;
    }
  }
  function new();
    records = new[512];
    foreach (records[i]) begin
      records[i].item = new;
      records[i].items[0] = new;
      records[i].marker = 52 + i;
    end
  endfunction
endclass

module t;
  Derived derived;
  Base obj;
  Leaf observer;
  Aggregate aggregate;
  initial begin
    int randomize_result;
    derived = new;
    obj = derived;
    observer = obj.left;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 0)
    `checkd((obj.data.size() != 0 || derived.extra != 14), 0)
    `checkd((obj.left != observer || obj.right != observer), 0)
    `checkd((observer.value != 11 || observer.shared_value != 12 || observer.stamp != 91), 0)
    `checkd((obj.posts != 0 || observer.posts != 0), 0)
    obj.fail_elements = 0;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 1)
    `checkd((obj.data.size() != 2 || derived.extra != 44), 0)
    `checkd((obj.left != observer || obj.right != observer), 0)
    `checkd((observer.value != 42 || observer.shared_value != 43), 0)
    `checkd((obj.posts != 1 || observer.posts == 0), 0)
    aggregate = new;
    // Shrink destroys element storage before rollback; grow also exercises
    // restoration of container shape. Object identities must survive both.
    for (int attempt = 0; attempt < 2; attempt++) begin
      observer = aggregate.records[511].item;
      randomize_result = aggregate.randomize();
      `checkd(randomize_result, 0)
      `checkd(aggregate.records.size(), 512)
      `checkd(aggregate.records[511].item == observer, 1)
      foreach (aggregate.records[i]) begin
        `checkd(aggregate.records[i].marker, 52 + i)
        `checkd(aggregate.records[i].item.value, 11)
        `checkd(aggregate.records[i].item.stamp, 91)
        `checkd(aggregate.records[i].items[0].value, 11)
        `checkd(aggregate.records[i].items[0].stamp, 91)
        `checkd(aggregate.records[i].item.posts, 0)
        `checkd(aggregate.records[i].items[0].posts, 0)
      end
      aggregate.target_size = 1024;
    end
    observer = aggregate.records[0].item;
    aggregate.target_size = 1;
    aggregate.fail_elements = 0;
    randomize_result = aggregate.randomize();
    `checkd(randomize_result, 1)
    `checkd(aggregate.records.size(), 1)
    `checkd(aggregate.records[0].item == observer, 1)
    `checkd(observer.posts, 1)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
