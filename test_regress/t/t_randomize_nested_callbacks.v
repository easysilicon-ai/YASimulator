// DESCRIPTION: Verilator: Nested randomization callback phases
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

class Helper;
  rand int value;
  int pres, posts;
  function void pre_randomize(); pres++; endfunction
  function void post_randomize(); posts++; endfunction
endclass

class InlineParent;
  rand Helper child;
  function new(); child = new; endfunction
endclass

class Leaf;
  rand int stamp = 3;
  rand int value = 11;
  int pres, posts;
  Helper helper;
  constraint c { value == 17; }
  function new(); helper = new; endfunction
  function void pre_randomize();
    int randomize_result;
    stamp = 91;
    pres++;
    // A user-initiated call is independent even inside another pre callback.
    randomize_result = helper.randomize();
    `checkd(randomize_result, 1)
  endfunction
  function void post_randomize();
    `checkd(value, 17)
    posts++;
  endfunction
endclass

class DerivedLeaf extends Leaf;
  int derived_pres;
  rand Helper grandchild;
  function new(); grandchild = new; endfunction
  function void pre_randomize();
    super.pre_randomize();
    derived_pres++;
  endfunction
endclass

// This type is randomized only through a struct, never by a direct call.
class RecordLeaf;
  rand int stamp = 3;
  rand int value = 11;
  int pres, posts;
  constraint c { value == 17; }
  function void pre_randomize(); stamp = 91; pres++; endfunction
  function void post_randomize(); posts++; endfunction
endclass

class Outer;
  typedef Leaf LeafType;
  typedef struct { RecordLeaf item; LeafType items[1]; int marker; } Record;
  rand LeafType fixed_array[1];
  rand LeafType dynamic_array[];
  rand LeafType queue_array[$];
  rand LeafType associative_array[int];
  rand LeafType matrix_array[1][1];
  rand LeafType direct;
  rand Record record;
  rand Record records[1];
  rand byte data[];
  bit fail_elements = 1;
  int pres, posts;
  DerivedLeaf derived_leaf;
  function new();
    Leaf queue_leaf;
    derived_leaf = new;
    fixed_array[0] = derived_leaf;
    dynamic_array = new[1];
    dynamic_array[0] = new;
    queue_leaf = new;
    queue_array.push_back(queue_leaf);
    associative_array[3] = new;
    matrix_array[0][0] = new;
    direct = new;
    record.item = new;
    record.items[0] = new;
    record.marker = 52;
    records[0].item = new;
    records[0].items[0] = new;
    records[0].marker = 53;
  endfunction
  constraint c {
    data.size() == 2;
    foreach (data[i]) {
      data[i] == 7;
      if (fail_elements) data[i] == 8;
    }
  }
  function void pre_randomize(); pres++; endfunction
  function void post_randomize(); posts++; endfunction
endclass

module t;
  Outer obj;
  InlineParent inline_obj;
  task automatic check_leaf(Leaf leaf, int pres, int posts);
    `checkd(leaf.pres, pres)
    `checkd(leaf.posts, posts)
    `checkd(leaf.helper.pres, pres)
    `checkd(leaf.helper.posts, pres)
    if (posts == 0) begin
      `checkd(leaf.stamp, 91)
      `checkd(leaf.value, 11)
    end
  endtask
  task automatic check_all(int pres, int posts);
    `checkd(obj.pres, pres)
    `checkd(obj.posts, posts)
    `checkd(obj.derived_leaf.derived_pres, pres)
    `checkd(obj.derived_leaf.grandchild.pres, pres)
    `checkd(obj.derived_leaf.grandchild.posts, posts)
    check_leaf(obj.fixed_array[0], pres, posts);
    check_leaf(obj.dynamic_array[0], pres, posts);
    check_leaf(obj.queue_array[0], pres, posts);
    check_leaf(obj.associative_array[3], pres, posts);
    check_leaf(obj.matrix_array[0][0], pres, posts);
    check_leaf(obj.direct, pres, posts);
    check_record(obj.record, pres, posts);
    check_record(obj.records[0], pres, posts);
  endtask
  task automatic check_record(Outer::Record record, int pres, int posts);
    `checkd(record.item.pres, pres)
    `checkd(record.item.posts, posts)
    check_leaf(record.items[0], pres, posts);
    if (posts == 0) begin
      `checkd(record.item.stamp, 91)
      `checkd(record.item.value, 11)
    end
  endtask
  initial begin
    int randomize_result;
    obj = new;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 0)
    `checkd(obj.data.size(), 0)
    `checkd(obj.record.marker, 52)
    `checkd(obj.records[0].marker, 53)
    check_all(1, 0);
    obj.fail_elements = 0;
    randomize_result = obj.randomize();
    `checkd(randomize_result, 1)
    `checkd(obj.data.size(), 2)
    check_all(2, 1);
    obj.fail_elements = 1;
    randomize_result = obj.randomize() with { data.size() == 2; };
    `checkd(randomize_result, 0)
    check_all(3, 1);
    `checkd(obj.record.item.stamp, 91)
    `checkd(obj.records[0].item.stamp, 91)
    obj.fail_elements = 0;
    obj.record.rand_mode(0);
    obj.records.rand_mode(0);
    randomize_result = obj.randomize();
    `checkd(randomize_result, 1)
    check_record(obj.record, 3, 1);
    check_record(obj.records[0], 3, 1);
    check_leaf(obj.fixed_array[0], 4, 2);
    inline_obj = new;
    randomize_result = inline_obj.randomize() with { child.value == 7; };
    `checkd(randomize_result, 1)
    `checkd(inline_obj.child.value, 7)
    `checkd(inline_obj.child.pres, 1)
    `checkd(inline_obj.child.posts, 1)
    randomize_result = inline_obj.randomize() with { child.value == 0; child.value == 1; };
    `checkd(randomize_result, 0)
    `checkd(inline_obj.child.value, 7)
    `checkd(inline_obj.child.pres, 2)
    `checkd(inline_obj.child.posts, 1)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
