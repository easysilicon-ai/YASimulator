// DESCRIPTION: Verilator: Typed fixed-array defaults with four-state indices
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps
class ArrayBox;
  int data;
  function new(int value);
    data = value;
  endfunction
endclass
interface ArrayPort;
  bit marker;
endinterface
module t;
  import "DPI-C" function chandle array_test_handle(input int index_value);
  ArrayPort p0();
  ArrayPort p1();
  ArrayBox boxes[2];
  ArrayBox chosen_box;
  virtual ArrayPort ports[2];
  virtual ArrayPort chosen_port;
  virtual ArrayPort expected_port;
  chandle handles[2];
  chandle chosen_handle;
  real numbers[2];
  real chosen_real;
  string words[2];
  string chosen_word;
  event events[2];
  event chosen_event;
  logic signed [31:0] index_value = 0;
  int event_hits[2] = '{0,0};
  int checks = 0;
  always @(events[0]) event_hits[0]++;
  always @(events[1]) event_hits[1]++;
  task automatic check(input bit condition, input string label_name);
    if (!condition) $fatal(1, "Typed array check failed: %s", label_name);
    checks++;
  endtask
  task automatic read_values;
    chosen_box = boxes[index_value];
    chosen_port = ports[index_value];
    chosen_handle = handles[index_value];
    chosen_real = numbers[index_value];
    chosen_word = words[index_value];
    chosen_event = events[index_value];
  endtask
  task automatic check_defaults;
    check(chosen_box == null, "class default");
    check(chosen_port == null, "virtual interface default");
    check(chosen_handle == null, "chandle default");
    check(chosen_real == 0.0, "real default");
    check(chosen_word == "", "string default");
    -> chosen_event;
    #1;
    check(event_hits[0] == 0 && event_hits[1] == 1, "invalid event must not alias element zero");
  endtask
  initial begin
    boxes[0] = new(17);
    boxes[1] = new(29);
    ports[0] = p0;
    ports[1] = p1;
    handles[0] = array_test_handle(0);
    handles[1] = array_test_handle(1);
    numbers[0] = 3.25;
    numbers[1] = 7.5;
    words[0] = "alpha";
    words[1] = "beta";
    #1;
    index_value = 1;
    read_values;
    expected_port = p1;
    check(chosen_box == boxes[1] && chosen_box.data == 29, "class element one");
    check(chosen_port == expected_port, "interface element one");
    check(chosen_handle == handles[1] && chosen_handle != handles[0], "chandle element one");
    check(chosen_real == 7.5, "real element one");
    check(chosen_word == "beta", "string element one");
    -> chosen_event;
    #1;
    check(event_hits[0] == 0 && event_hits[1] == 1, "event element one");
    index_value = 'x;
    check($isunknown(index_value), "X index preserved");
    read_values;
    check_defaults;
    index_value = 'z;
    check($isunknown(index_value), "Z index preserved");
    read_values;
    check_defaults;
    index_value = 5;
    read_values;
    check_defaults;
    index_value = 0;
    read_values;
    check(chosen_real == 3.25, "fractional real element zero");
    check(chosen_box == boxes[0] && chosen_box.data == 17, "class element zero");
    -> chosen_event;
    #1;
    check(event_hits[0] == 1 && event_hits[1] == 1, "event element zero");
    check(checks == 29, "assertion count");
    $display("TYPED_ARRAY_DEFAULT_ORACLE_PASS checks=%0d types=event,class,vif,chandle,real,string", checks);
    $display("*-* All Finished *-*");
    $finish;
  end
  initial begin
    #20;
    $fatal(1, "Typed array oracle timeout");
  end
endmodule
