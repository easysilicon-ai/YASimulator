// DESCRIPTION: Verilator: Unchanged library objects survive additional packages
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

`timescale 1ns/1ps

`ifdef ADD_EXTRA_LIBRARY
typedef struct {
  bit [12:0] value;
} ProjectRecord;

class ProjectWorker extends cache_core::Worker#(1);
  function int restricted(int expected_value);
    return this.randomize(sample) with { int'(sample) == local::expected_value; };
  endfunction
  function void pre_randomize();
    pre_calls += 3;
  endfunction
  function void post_randomize();
    post_calls += 5;
  endfunction
endclass

class ProjectCaller;
  cache_core::Worker#(1) item;
  int bias = 17;
  function new(cache_core::Worker#(1) target);
    item = target;
  endfunction
  function int choose_array(int length);
    return item.randomize() with {
      data.size() == local::length;
      foreach (data[i]) int'(data[i]) == i + local::bias;
    };
  endfunction
endclass
`endif

module t;
  cache_link link();
`ifdef ADD_EXTRA_LIBRARY
  cache_core::Worker#(1) receiver_item;
  int receiver_calls;
  function cache_core::Worker#(1) get_worker(bit return_null);
    ++receiver_calls;
    return return_null ? null : receiver_item;
  endfunction
`endif
  initial begin
    cache_core::Worker#(1) a;
    cache_core::Worker#(2) b;
    cache_core::Worker#(3) c;
    cache_core::Worker#(4) d;
    cache_core::FactoryOwner owner;
    cache_core::RestrictedCaller restricted_caller;
    cache_core::ModeWorker plain;
    cache_core::TypeOwner type_owner;
    cache_core::Record record_value;
    virtual cache_link link_handle;
`ifdef PRINT_LIBRARY
    string rendered;
`endif
`ifdef ADD_EXTRA_LIBRARY
    cache_extra::Worker extra;
    cache_extra::Worker copy;
    cache_extra::DerivedWorker derived;
    cache_core::Worker#(1) base_alias;
    time before_step;
    ProjectWorker project_worker;
    cache_core::Worker#(1) project_alias;
    ProjectCaller project_caller;
    cache_core::Worker#(1) missing;
    bit [6:0] saved_data[];
    int pre_before;
    int post_before;
    int rand_result;
    extra = new;
    `checkd(extra.foreign_specialization.apply(5), 14);
    `checkd(extra.foreign_type.width(), 7);
    `checkd(extra.foreign_type.echo(7'h45), 7'h45);
    `checkd(extra.randomize(), 1);
    project_worker = new;
    project_alias = project_worker;
    derived = new;
    derived.set_state(41);
    base_alias = derived;
    `checkd(base_alias.apply(1), 42);
    before_step = $time;
    base_alias.call_step(1);
    `checkd(base_alias.state, 43);
    `checkd($time, before_step + 1);
`endif
    a = new;
    b = new;
    c = new;
    d = new;
    owner = new;
    restricted_caller = new;
    plain = new;
    type_owner = new;
    `checkd(type_owner.item.width(), 32);
    `checkd(type_owner.item.echo(32'h12345678), 32'h12345678);
    plain.data = new[3];
    `checkd(plain.randomize(), 1);
    `checkd(plain.data.size(), 3);
    a.data = new[3];
    restricted_caller.item.data = new[2];
    foreach (restricted_caller.item.data[i]) restricted_caller.item.data[i] = 7'(91 + i);
    record_value = '{value: 7'h65};
    link_handle = link;
`ifndef NO_DELAY
    #1;
`endif
    for (int value = 0; value < 4; ++value) begin
      restricted_caller.item.retained = 13'(value + 77);
      `checkd(restricted_caller.choose(value + 61), 1);
      `checkd(int'(restricted_caller.item.sample), value + 61);
      `checkd(int'(restricted_caller.item.retained), value + 77);
      `checkd(restricted_caller.item.sample.rand_mode(), 1);
      `checkd(restricted_caller.item.retained.rand_mode(), 1);
      `checkd(restricted_caller.item.data.size(), 2);
      foreach (restricted_caller.item.data[i])
        `checkd(int'(restricted_caller.item.data[i]), 91 + i);
      record_value.value = value[6:0];
      `checkd(a.check_record(record_value), value == 1);
      `checkd(a.record_calls, value + 1);
      `checkd(a.choose(value + 3), 1);
      `checkd(int'(a.sample), value + 3);
      `checkd(a.pre_calls, 0);
      `checkd(a.post_calls, 0);
      `checkd(a.data.size(), 3);
`ifdef ADD_EXTRA_LIBRARY
      `checkd(base_alias.choose(value + 7), 1);
      `checkd(int'(base_alias.sample), value + 7);
      `checkd(base_alias.pre_calls, value + 1);
      `checkd(base_alias.post_calls, value + 1);
      `checkd(project_alias.choose(value + 31), 1);
      `checkd(int'(project_alias.sample), value + 31);
      `checkd(project_alias.pre_calls, 3 * (2 * value + 1));
      `checkd(project_alias.post_calls, 5 * (2 * value + 1));
      `checkd(project_worker.restricted(value + 71), 1);
      `checkd(int'(project_alias.sample), value + 71);
      `checkd(project_alias.pre_calls, 6 * (value + 1));
      `checkd(project_alias.post_calls, 10 * (value + 1));
`endif
      `checkd(a.apply(value) + b.apply(value) + c.apply(value) + d.apply(value), 4 * value + 10);
      `checkd(owner.apply(value), value + 7);
`ifdef ADD_EXTRA_LIBRARY
      `checkd(extra.apply(value), value * (value + 1) / 2);
`endif
    end
`ifdef ADD_EXTRA_LIBRARY
    project_caller = new(a);
    `checkd(project_caller.choose_array(5), 1);
    `checkd(a.data.size(), 5);
    foreach (a.data[i]) `checkd(int'(a.data[i]), i + project_caller.bias);
    saved_data = a.data;
    a.data.rand_mode(0);
    `checkd(a.randomize() with { data.size() == 5; sample == 7'd42; }, 1);
    `checkd(int'(a.sample), 42);
    `checkd(a.randomize() with { data.size() == 6; }, 0);
    `checkd(a.data.size(), 5);
    foreach (a.data[i]) `checkd(a.data[i], saved_data[i]);
    a.data.rand_mode(1);
    `checkd(a.randomize() with {
      data.size() == 4;
      foreach (data[i]) int'(data[i]) == i + 33;
    }, 1);
    `checkd(a.data.size(), 4);
    foreach (a.data[i]) `checkd(int'(a.data[i]), i + 33);
    saved_data = a.data;
    `checkd(a.randomize() with { data.size() == 6; sample == 0; sample == 1; }, 0);
    `checkd(a.data.size(), 4);
    foreach (a.data[i]) `checkd(a.data[i], saved_data[i]);
    `checkd(missing.randomize() with { data.size() == 4; }, 0);
    `checkd(a.randomize() with {
      queue_data.size() == 3;
      foreach (queue_data[i]) int'(queue_data[i]) == 71 + i;
      mode == cache_core::MODE_B;
      shared == 7'd23;
    }, 1);
    `checkd(a.queue_data.size(), 3);
    foreach (a.queue_data[i]) `checkd(int'(a.queue_data[i]), 71 + i);
    `checkd(a.mode, cache_core::MODE_B);
    `checkd(cache_core::Worker#(1)::shared, 23);
    pre_before = project_alias.pre_calls;
    post_before = project_alias.post_calls;
    `checkd(project_alias.randomize() with { data.size() == 2; sample == 7'd53; }, 1);
    `checkd(project_alias.data.size(), 2);
    `checkd(project_alias.sample, 53);
    `checkd(project_alias.pre_calls, pre_before + 3);
    `checkd(project_alias.post_calls, post_before + 5);
    pre_before = a.child.pre_calls;
    post_before = a.child.post_calls;
    `checkd(a.randomize() with { child.value == 7'd63; }, 1);
    `checkd(a.child.value, 63);
    `checkd(a.child.pre_calls, pre_before + 1);
    `checkd(a.child.post_calls, post_before + 1);
    `checkd(a.randomize() with { child.value == 0; child.value == 1; }, 0);
    `checkd(a.child.value, 63);
    `checkd(a.child.pre_calls, pre_before + 2);
    `checkd(a.child.post_calls, post_before + 1);
    pre_before = a.child.pre_calls;
    post_before = a.child.post_calls;
    `checkd(a.child.randomize() with { value == 71; }, 1);
    `checkd(a.child.value, 71);
    `checkd(a.child.pre_calls, pre_before + 1);
    `checkd(a.child.post_calls, post_before + 1);
    plain.inherited = 11;
    cache_core::ModeWorker::shared = 13;
    foreach (plain.data[i]) plain.data[i] = 7'(81 + i);
    `checkd(plain.randomize(sample) with { sample == 31; }, 1);
    `checkd(plain.sample, 31);
    `checkd(plain.inherited, 11);
    `checkd(cache_core::ModeWorker::shared, 13);
    foreach (plain.data[i]) `checkd(int'(plain.data[i]), 81 + i);
    plain.data.rand_mode(0);
    `checkd(plain.randomize() with { data.size() == 4; }, 0);
    `checkd(plain.data.size(), 3);
    foreach (plain.data[i]) `checkd(int'(plain.data[i]), 81 + i);
    plain.data.rand_mode(1);
    plain.sample_c.constraint_mode(0);
    `checkd(plain.randomize() with { sample == 7; }, 1);
    `checkd(plain.sample, 7);
    plain.sample_c.constraint_mode(1);
    `checkd(plain.randomize() with { sample == 7; }, 0);
    `checkd(plain.sample, 7);
    plain.inherited_c.constraint_mode(0);
    `checkd(plain.randomize() with { inherited == 1; sample == 17; }, 1);
    `checkd(plain.inherited, 1);
    plain.inherited_c.constraint_mode(1);
    `checkd(plain.randomize() with { inherited == 1; sample == 17; }, 0);
    `checkd(plain.inherited, 1);
    plain.shared.rand_mode(0);
    cache_core::ModeWorker::shared = 13;
    `checkd(plain.randomize() with { shared == 13; }, 1);
    `checkd(cache_core::ModeWorker::shared, 13);
    plain.shared.rand_mode(1);
    plain.shared_c.constraint_mode(0);
    `checkd(plain.randomize() with { shared == 97; }, 1);
    `checkd(cache_core::ModeWorker::shared, 97);
    plain.shared_c.constraint_mode(1);
    `checkd(plain.randomize() with { shared == 97; }, 0);
    `checkd(cache_core::ModeWorker::shared, 97);
    receiver_item = a;
    receiver_calls = 0;
    rand_result = get_worker(0).randomize();
    `checkd(rand_result, 1);
    `checkd(receiver_calls, 1);
    rand_result = get_worker(1).randomize();
    `checkd(rand_result, 0);
    `checkd(receiver_calls, 2);
    copy = extra.duplicate();
    `checkd(copy.apply(0), 6);
`endif
`ifdef PRINT_LIBRARY
    rendered = $sformatf("%p", a);
    `checkd(rendered.len() > 5, 1);
    rendered = $sformatf("%p", record_value);
    `checkd(rendered.len() > 5, 1);
    rendered = $sformatf("%p", link_handle);
    `checkd(rendered.len() > 0, 1);
`endif
    a.call_step(6);
    `checkd(a.state, 7);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
