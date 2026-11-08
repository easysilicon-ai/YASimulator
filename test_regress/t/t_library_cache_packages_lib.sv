// DESCRIPTION: Verilator: Cache a package independently of other library packages
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

interface cache_link;
  bit [6:0] data;
endinterface

package cache_core;
  class TypeBox #(type T = int);
    T value;
    function int width();
      return $bits(T);
    endfunction
    function T echo(T item);
      value = item;
      return value;
    endfunction
  endclass
  class TypeOwner;
    TypeBox#() item;
    function new();
      item = new;
    endfunction
  endclass
  typedef enum bit [6:0] {MODE_A = 3, MODE_B = 9} Mode;
  typedef struct {
    bit [6:0] value;
  } Record;
  class ModeBase;
    rand bit [6:0] inherited;
    constraint inherited_c { inherited inside {[9:39]}; }
  endclass
  class ModeWorker extends ModeBase;
    rand bit [6:0] sample;
    rand bit [6:0] data[];
    static rand bit [6:0] shared;
    constraint sample_c { sample inside {[17:73]}; }
    static constraint shared_c { shared inside {[3:63]}; }
  endclass
  class NestedItem;
    rand bit [6:0] value;
    int pre_calls;
    int post_calls;
    function void pre_randomize();
      ++pre_calls;
    endfunction
    function void post_randomize();
      ++post_calls;
    endfunction
  endclass
  class Worker #(int OFFSET = 1);
    int state = OFFSET;
    rand bit [6:0] sample;
    rand bit [12:0] retained;
    rand bit [6:0] data[];
    rand bit [6:0] queue_data[$];
    rand Mode mode;
    static rand bit [6:0] shared;
    rand NestedItem child;
    function new();
      child = new;
    endfunction
    int pre_calls;
    int post_calls;
    int record_calls;
    function bit record_matches(Record data);
      ++record_calls;
      return int'(data.value) == state;
    endfunction
    function bit check_record(Record data);
      return record_matches(data) && data.value != 0;
    endfunction
    function int choose(int expected_value);
      return this.randomize() with { int'(sample) == expected_value; };
    endfunction
    virtual function void set_state(int value);
      // verilator no_inline_task
      state = value;
    endfunction
    function int apply(int value);
      return value + state;
    endfunction
    virtual task hook();
    endtask
    virtual task step(int value);
      state += value;
    endtask
    task call_step(int value);
      hook();
      step(value);
    endtask
  endclass

  class RestrictedCaller;
    Worker#(1) item;
    function new();
      item = new;
    endfunction
    function int choose(int expected_value);
      return item.randomize(sample) with { int'(sample) == expected_value; };
    endfunction
  endclass

  class Factory #(type T = Worker#(1));
    function T create();
      T result = new;
      return result;
    endfunction
  endclass

  class FactoryOwner;
    Factory#() factory;
    function new();
      factory = new;
    endfunction
    function int apply(int value);
      Worker#(1) item = factory.create();
      item.set_state(7);
      return item.apply(value);
    endfunction
  endclass
endpackage
