// DESCRIPTION: Verilator: Additional library consumers preserve existing cached code
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

package cache_extra;
  class DerivedWorker extends cache_core::Worker#(1);
    function void pre_randomize();
      ++pre_calls;
    endfunction
    function void post_randomize();
      ++post_calls;
    endfunction
    virtual task step(int value);
      #1;
      state += value + 1;
    endtask
  endclass

  int total;
  function int bump(int value);
    total += value;
    return total;
  endfunction
  class Worker;
    cache_core::Factory#(Worker) factory;
    cache_core::Worker#(9) foreign_specialization;
    cache_core::TypeBox#(bit [6:0]) foreign_type;
    rand bit [6:0] salt;
    event notified;
    covergroup values;
      coverpoint salt { bins sampled[] = {[0:127]}; }
    endgroup
    function new();
      values = new;
      factory = new;
      foreign_specialization = new;
      foreign_type = new;
    endfunction
    function Worker duplicate();
      return factory.create();
    endfunction
    function int apply(int value);
      ->notified;
      values.sample();
      return bump(value);
    endfunction
  endclass
endpackage
