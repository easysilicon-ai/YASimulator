// DESCRIPTION: Verilator: Typed defaults for invalid aggregate array reads
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

`timescale 1ns/1ps
class DefaultBox;
  int value;
  function new(int number); value = number; endfunction
endclass
interface DefaultPort;
  bit marker;
endinterface
module t;
  import "DPI-C" function chandle array_test_handle(input int index_value);
  DefaultPort p0();
  DefaultPort p1();
  typedef int row_t[2];
  typedef int queue_t[$];
  typedef int dynamic_t[];
  typedef int associative_t[string];
  typedef struct { int key = 5; real number; } nested_t;
  typedef struct {
    int preset = 7;
    bit valid;
    real number;
    string text;
    DefaultBox box;
    virtual DefaultPort port;
    chandle handle;
    event signal_event;
    nested_t nested;
    row_t row;
  } record_t;
  record_t records[2];
  record_t selected;
  row_t rows[2];
  row_t selected_row;
  queue_t queues[2];
  queue_t selected_queue;
  queue_t empty_queue;
  dynamic_t dynamics[2];
  dynamic_t selected_dynamic;
  associative_t maps[2];
  associative_t selected_map;
  event events[2];
  int event_hits[2] = '{0, 0};
  int index_calls = 0;
  int checks = 0;
  logic signed [31:0] index_value;
  always @(events[0]) event_hits[0]++;
  always @(events[1]) event_hits[1]++;
  function automatic int next_index();
    index_calls++;
    return index_value;
  endfunction
  task automatic check(input bit condition, input string message);
    if (!condition) $display("Aggregate default check: %s", message);
    `checkh(condition, 1'b1);
    checks++;
  endtask
  task automatic read_all;
    selected = records[index_value];
    selected_row = rows[index_value];
    selected_queue = queues[index_value];
    selected_dynamic = dynamics[index_value];
    selected_map = maps[index_value];
  endtask
  task automatic check_defaults;
    check(selected.preset == 7 && !selected.valid, "declaration initializer and bit");
    check(selected.number == 0.0 && selected.text == "", "real/string defaults");
    check(selected.box == null && selected.port == null && selected.handle == null,
          "handle members");
    check(selected.nested.key == 5 && selected.nested.number == 0.0,
          "nested member initializer");
    check(selected.row[0] == 0 && selected.row[1] == 0, "fixed array member");
    check(selected_row[0] == 0 && selected_row[1] == 0, "whole fixed array");
    check(selected_queue.size() == 0, "whole queue");
    check(selected_dynamic.size() == 0, "whole dynamic array");
    check(selected_map.num() == 0, "whole associative array");
    -> selected.signal_event;
    #1;
    check(event_hits[0] == 0 && event_hits[1] == 1, "default event member is null");
  endtask
  initial begin
    records[0].preset = 13;
    records[0].valid = 1;
    records[0].number = 1.5;
    records[0].text = "first";
    records[0].box = new(11);
    records[0].port = p0;
    records[0].handle = array_test_handle(0);
    records[0].signal_event = events[0];
    records[0].nested.key = 19;
    records[0].nested.number = 2.5;
    records[0].row = '{11, 17};
    records[1].preset = 29;
    records[1].valid = 1;
    records[1].number = 3.25;
    records[1].text = "second";
    records[1].box = new(23);
    records[1].port = p1;
    records[1].handle = array_test_handle(1);
    records[1].signal_event = events[1];
    records[1].nested.key = 31;
    records[1].nested.number = 4.5;
    records[1].row = '{23, 29};
    rows[0] = '{11, 17}; rows[1] = '{23, 29};
    queues[0] = '{11}; queues[1] = '{23, 29};
    dynamics[0] = new[1]; dynamics[0][0] = 11;
    dynamics[1] = new[2]; dynamics[1][0] = 23; dynamics[1][1] = 29;
    maps[0]["first"] = 11; maps[1]["second"] = 23;
    #1;
    index_value = 1;
    read_all;
    check(selected.preset == 29 && selected.valid && selected.box.value == 23,
          "valid structure");
    check(selected_row[1] == 29 && selected_queue.size() == 2
          && selected_dynamic.size() == 2 && selected_map["second"] == 23,
          "valid containers");
    -> selected.signal_event;
    #1;
    check(event_hits[0] == 0 && event_hits[1] == 1, "valid event member");
    index_value = 2; read_all; check_defaults;
    index_value = 3; read_all; check_defaults;
    index_value = -1; read_all; check_defaults;
    index_value = 5;
    selected = records[next_index()];
    check(index_calls == 1 && selected.preset == 7, "index evaluated once on invalid read");
    index_value = 1;
    selected = records[next_index()];
    check(index_calls == 2 && selected.preset == 29, "index evaluated once on valid read");
`ifdef CHECK_XZ
    index_value = 'x;
    check($isunknown(index_value), "X index preserved");
    read_all; check_defaults;
    index_value = 'z;
    check($isunknown(index_value), "Z index preserved");
    read_all; check_defaults;
`endif
    // A field read must evaluate a side-effecting index once without copying the record.
    index_value = 1;
    check(records[next_index()].preset == 29, "valid field read");
    check(index_calls == 3, "valid field index evaluated once");
    index_value = 3;
    check(records[next_index()].preset == 7, "invalid field read");
    check(index_calls == 4, "invalid field index evaluated once");
    check(queues[index_value].size() == 0, "invalid queue method");
    check(queues[index_value].product() == empty_queue.product(), "default queue reduction");
    index_value = 1;
    check(queues[index_value].pop_front() == 23, "valid queue pop");
    check(queues[1].size() == 1 && queues[1][0] == 29, "queue method keeps original receiver");
    $display("AGGREGATE_DEFAULT_PASS checks=%0d", checks);
    $write("*-* All Finished *-*\n");
    $finish;
  end
  initial begin
    #100;
    $fatal(1, "Default families timeout");
  end
endmodule
