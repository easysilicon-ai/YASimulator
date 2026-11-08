// DESCRIPTION: Verilator: Four-state dynamic-array element storage
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  class holder;
    logic [3:0] data[];

    function new;
      data = new[2];
      data[0] = 4'bx01z;
      data[1] = 4'b1zx0;
    endfunction

    function bit exact_data;
      return data[0] === 4'bx01z && data[1] === 4'b1zx0;
    endfunction
  endclass

  class transaction;
    logic [1:0] status;

    function new(logic [1:0] initial_status);
      status = initial_status;
    endfunction
  endclass

  bit clk = 0;
  int phase = 0;
  logic [3:0] values[];
  logic [3:0] copied[];
  logic [1:0] read_index;
  logic [1:0] write_index;
  integer source_queue[$];
  integer source_dynamic[];
  integer source_assoc[int];
  integer found_queue[$];
  transaction transaction_queue[$];
  transaction found_transactions[$];
  transaction transaction_item;
  bit [7:0] twostate_queue[$];
  bit [7:0] twostate_assoc[int];
  logic [7:0] method_arg;
  logic [31:0] assoc_index;

  int default_hits = 0;
  int element_hits = 0;
  int unknown_index_hits = 0;
  int known_write_hits = 0;
  int suppressed_write_hits = 0;
  int copy_hits = 0;
  int shrink_hits = 0;
  int delete_hits = 0;
  bit task_array_ok = 0;
  bit class_array_ok = 0;
  holder object;
  int index_calls = 0;
  int predicate_calls = 0;

  function automatic int impure_index;
    index_calls++;
    return 2;
  endfunction

  function automatic bit select_low_index(input integer value, input int index);
    predicate_calls++;
    return index < 2;
  endfunction

  c_default: cover property (@(posedge clk)
      phase == 1 && values.size() == 3
      && $isunknown(values[0]) && $isunknown(values[1]) && $isunknown(values[2]))
    default_hits++;
  c_elements: cover property (@(posedge clk)
      phase == 2 && values[0] === 4'b10xz
      && values[1] === 4'bz101 && values[2] === 4'b0101)
    element_hits++;
  c_unknown_index: cover property (@(posedge clk)
      phase == 3 && $isunknown(values[read_index]))
    unknown_index_hits++;
  c_known_write: cover property (@(posedge clk)
      phase == 4 && values[2] === 4'bzx10)
    known_write_hits++;
  c_suppressed_write: cover property (@(posedge clk)
      phase == 5 && values[2] === 4'bzx10)
    suppressed_write_hits++;
  c_copy: cover property (@(posedge clk)
      phase == 6 && copied.size() == 5
      && copied[0] === 4'b10xz && copied[1] === 4'bz101
      && copied[2] === 4'bzx10
      && $isunknown(copied[3]) && $isunknown(copied[4]))
    copy_hits++;
  c_shrink: cover property (@(posedge clk)
      phase == 7 && copied.size() == 2
      && copied[0] === 4'b10xz && copied[1] === 4'bz101)
    shrink_hits++;
  c_delete: cover property (@(posedge clk)
      phase == 8 && copied.size() == 0 && $isunknown(copied[0]))
    delete_hits++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  task automatic check_array(input logic [3:0] arg[], output bit passed);
    logic [3:0] local_copy[];
    local_copy = arg;
    passed = local_copy.size() == 3
             && local_copy[0] === 4'b10xz
             && local_copy[1] === 4'bz101
             && local_copy[2] === 4'b0101;
  endtask

  initial begin
    values = new[3];
    phase = 1;
    tick();

    values[0] = 4'b10xz;
    values[1] = 4'bz101;
    values[2] = 4'b0101;
    check_array(values, task_array_ok);
    object = new;
    class_array_ok = object.exact_data();
    phase = 2;
    tick();

    read_index = 2'bx;
    phase = 3;
    tick();

    values[impure_index()] = 4'bzx10;
    phase = 4;
    tick();

    write_index = 2'bx;
    values[write_index] = 4'b1111;
    phase = 5;
    tick();

    copied = new[5](values);
    phase = 6;
    tick();

    copied = new[2](copied);
    phase = 7;
    tick();

    copied.delete();
    phase = 8;
    tick();

    source_queue.delete();
    source_queue.push_back(1);
    source_queue.push_back('x);
    source_queue.push_back(3);
    found_queue = source_queue.find with (item.index < 2);
    `checkd(found_queue.size(), 2);
    `checkd(found_queue[0] === 1, 1);
    `checkd(found_queue[1] === 'x, 1);
    found_queue = source_queue.find with (item == 3);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 3, 1);
    found_queue = source_queue.find_first with (item.index == 1);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 'x, 1);
    found_queue = source_queue.find_last with (item.index < 2);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 'x, 1);
    found_queue = source_queue.find_first with (item == 9);
    `checkd(found_queue.size(), 0);
    predicate_calls = 0;
    found_queue = source_queue.find with (select_low_index(item, item.index));
    `checkd(found_queue.size(), 2);
    `checkd(found_queue[0] === 1, 1);
    `checkd(found_queue[1] === 'x, 1);
    `checkd(predicate_calls, source_queue.size());

    source_queue.delete();
    source_queue.push_back(0);
    source_queue.push_back('z);
    source_queue.push_back(3);
    found_queue = source_queue.find with (item == 0);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 0, 1);
    found_queue = source_queue.find with (item === 'z);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 'z, 1);
    found_queue = source_queue.find_first with (item == 3);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 3, 1);
    found_queue = source_queue.find_last with (item == 0);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 0, 1);

    source_dynamic = new[3];
    source_dynamic[0] = 'z;
    source_dynamic[1] = 0;
    source_dynamic[2] = 'x;
    found_queue = source_dynamic.find with (item == 0);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 0, 1);
    found_queue = source_dynamic.find with (item === 'x);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 'x, 1);

    source_assoc.delete();
    source_assoc[3] = 0;
    source_assoc[9] = 'z;
    source_assoc[12] = 'x;
    found_queue = source_assoc.find with (item == 0);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 0, 1);
    found_queue = source_assoc.find with (item === 'z);
    `checkd(found_queue.size(), 1);
    `checkd(found_queue[0] === 'z, 1);

    transaction_item = new(2'b00);
    transaction_queue.push_back(transaction_item);
    transaction_item = new(2'bxx);
    transaction_queue.push_back(transaction_item);
    transaction_item = new(2'b10);
    transaction_queue.push_back(transaction_item);
    found_transactions
        = transaction_queue.find with ((item.status != 2'b10) && (item.status == 2'b00));
    `checkd(found_transactions.size(), 1);
    `checkd(found_transactions[0].status, 2'b00);

    method_arg = 8'bx101_0101;
    twostate_queue.push_back(method_arg);
    `checkd(twostate_queue.size(), 1);
    `checkd(twostate_queue[0], 8'h55);

    twostate_assoc[0] = 8'h5a;
    twostate_assoc[1] = 8'ha5;
    assoc_index = 1;
    `checkd(twostate_assoc[assoc_index], 8'ha5);
    assoc_index = 'x;
    // IEEE 1800-2023 7.8.6: An X/Z index returns the default, not element zero.
    `checkd(twostate_assoc[assoc_index], 8'h00);

    `checkd(default_hits, 1);
    `checkd(element_hits, 1);
    `checkd(unknown_index_hits, 1);
    `checkd(known_write_hits, 1);
    `checkd(suppressed_write_hits, 1);
    `checkd(copy_hits, 1);
    `checkd(shrink_hits, 1);
    `checkd(delete_hits, 1);
    `checkd(task_array_ok, 1);
    `checkd(class_array_ok, 1);
    `checkd(index_calls, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
