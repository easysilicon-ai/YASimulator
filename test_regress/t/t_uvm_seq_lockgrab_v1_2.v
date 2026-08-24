// DESCRIPTION: Verilator: UVM 1.2 sequence lock/grab arbitration, kill, and nesting test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

package seq_lockgrab_pkg;
  import uvm_pkg::*;

  class lg_item extends uvm_sequence_item;
    int tag;

    `uvm_object_utils(lg_item)

    function new(string name = "lg_item");
      super.new(name);
    endfunction
  endclass

  class lg_driver extends uvm_driver #(lg_item);
    `uvm_component_utils(lg_driver)

    // Received tag order, observed by the test
    int received[$];

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task run_phase(uvm_phase phase);
      lg_item req;
      forever begin
        seq_item_port.get_next_item(req);
        received.push_back(req.tag);
        #1;
        seq_item_port.item_done();
      end
    endtask
  endclass

  // Sends tags base..base+count-1, grabbing the sequencer first
  class lg_grab_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_grab_seq)

    int base;
    int count;

    function new(string name = "lg_grab_seq");
      super.new(name);
    endfunction

    task body();
      lg_item req;
      grab();
      if (!has_lock()) uvm_report_fatal("GRAB", "has_lock false after grab()");
      for (int i = 0; i < count; i++) begin
        req = lg_item::type_id::create("req");
        req.tag = base + i;
        start_item(req);
        finish_item(req);
      end
      ungrab();
      if (has_lock()) uvm_report_fatal("GRAB", "has_lock true after ungrab()");
    endtask
  endclass

  // Sends tags base..base+count-1 with no arbitration control
  class lg_plain_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_plain_seq)

    int base;
    int count;

    function new(string name = "lg_plain_seq");
      super.new(name);
    endfunction

    task body();
      lg_item req;
      for (int i = 0; i < count; i++) begin
        req = lg_item::type_id::create("req");
        req.tag = base + i;
        start_item(req);
        finish_item(req);
      end
    endtask
  endclass

  // Sends tags base..base+count-1, holding the sequencer with lock()
  class lg_lock_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_lock_seq)

    int base;
    int count;

    function new(string name = "lg_lock_seq");
      super.new(name);
    endfunction

    task body();
      lg_item req;
      lock();
      for (int i = 0; i < count; i++) begin
        req = lg_item::type_id::create("req");
        req.tag = base + i;
        start_item(req);
        finish_item(req);
      end
      unlock();
    endtask
  endclass

  // Parent starts a child sequence on the same sequencer (nesting)
  class lg_child_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_child_seq)

    function new(string name = "lg_child_seq");
      super.new(name);
    endfunction

    task body();
      lg_item req;
      for (int i = 40; i < 42; i++) begin
        req = lg_item::type_id::create("req");
        req.tag = i;
        start_item(req);
        finish_item(req);
      end
    endtask
  endclass

  class lg_parent_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_parent_seq)

    function new(string name = "lg_parent_seq");
      super.new(name);
    endfunction

    task body();
      lg_child_seq child;
      lg_item req;
      req = lg_item::type_id::create("req");
      req.tag = 39;
      start_item(req);
      finish_item(req);
      child = lg_child_seq::type_id::create("child");
      child.start(get_sequencer(), this);
      req = lg_item::type_id::create("req");
      req.tag = 42;
      start_item(req);
      finish_item(req);
    endtask
  endclass

  // Long-running sequence used for the kill() check
  class lg_long_seq extends uvm_sequence #(lg_item);
    `uvm_object_utils(lg_long_seq)

    function new(string name = "lg_long_seq");
      super.new(name);
    endfunction

    task body();
      lg_item req;
      for (int i = 0; i < 200; i++) begin
        req = lg_item::type_id::create("req");
        req.tag = 1000 + i;
        start_item(req);
        finish_item(req);
      end
    endtask
  endclass

  class lg_env extends uvm_env;
    `uvm_component_utils(lg_env)

    lg_driver driver;
    uvm_sequencer #(lg_item) sequencer;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      driver = lg_driver::type_id::create("driver", this);
      sequencer = uvm_sequencer #(lg_item)::type_id::create("sequencer", this);
    endfunction

    function void connect_phase(uvm_phase phase);
      driver.seq_item_port.connect(sequencer.seq_item_export);
    endfunction
  endclass

  class lg_test extends uvm_test;
    `uvm_component_utils(lg_test)

    lg_env env;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      env = lg_env::type_id::create("env", this);
    endfunction

    // Check that tags base..base+count-1 are contiguous in the received stream
    function void check_contiguous(int base, int count, string what);
      int first = -1;
      foreach (env.driver.received[i]) begin
        if (env.driver.received[i] == base) begin
          first = i;
          break;
        end
      end
      if (first < 0) uvm_report_fatal("ARB", $sformatf("%s: tag %0d never received", what, base));
      for (int i = 0; i < count; i++) begin
        if (first + i >= env.driver.received.size())
          uvm_report_fatal("ARB", $sformatf("%s: stream truncated", what));
        if (env.driver.received[first + i] != base + i)
          uvm_report_fatal("ARB",
                           $sformatf("%s: tag %0d interleaved at stream index %0d",
                                     what, base + i, first + i));
      end
    endfunction

    task run_phase(uvm_phase phase);
      lg_grab_seq grab_seq;
      lg_plain_seq plain_seq;
      lg_lock_seq lock_seq;
      lg_plain_seq plain2_seq;
      lg_parent_seq parent_seq;
      lg_long_seq long_seq;
      int long_count;

      phase.raise_objection(this);

      // grab() must exclude a concurrently running plain sequence
      grab_seq = lg_grab_seq::type_id::create("grab_seq");
      grab_seq.base = 10;
      grab_seq.count = 3;
      plain_seq = lg_plain_seq::type_id::create("plain_seq");
      plain_seq.base = 20;
      plain_seq.count = 3;
      fork
        grab_seq.start(env.sequencer);
        plain_seq.start(env.sequencer);
      join
      check_contiguous(10, 3, "grab");
      check_contiguous(20, 3, "plain-after-grab");

      // lock() must likewise exclude a concurrent plain sequence
      env.driver.received.delete();
      lock_seq = lg_lock_seq::type_id::create("lock_seq");
      lock_seq.base = 30;
      lock_seq.count = 2;
      plain2_seq = lg_plain_seq::type_id::create("plain2_seq");
      plain2_seq.base = 50;
      plain2_seq.count = 2;
      fork
        lock_seq.start(env.sequencer);
        plain2_seq.start(env.sequencer);
      join
      check_contiguous(30, 2, "lock");
      check_contiguous(50, 2, "plain-after-lock");

      // Nested sequence: parent items bracket the child items
      env.driver.received.delete();
      parent_seq = lg_parent_seq::type_id::create("parent_seq");
      parent_seq.start(env.sequencer);
      if (env.driver.received.size() != 4)
        uvm_report_fatal("NEST", "nested sequence item count mismatch");
      if (env.driver.received[0] != 39 || env.driver.received[1] != 40
          || env.driver.received[2] != 41 || env.driver.received[3] != 42)
        uvm_report_fatal("NEST", "nested sequence ordering mismatch");

      // kill() must stop a running sequence and leave the sequencer usable
      env.driver.received.delete();
      long_seq = lg_long_seq::type_id::create("long_seq");
      fork
        long_seq.start(env.sequencer);
      join_none
      wait (env.driver.received.size() == 5);
      long_seq.kill();
      #10;
      long_count = env.driver.received.size();
      if (long_count != 5)
        uvm_report_fatal("KILL", $sformatf("killed sequence kept running (%0d items)",
                                           long_count));
      plain_seq = lg_plain_seq::type_id::create("plain3_seq");
      plain_seq.base = 60;
      plain_seq.count = 2;
      plain_seq.start(env.sequencer);
      check_contiguous(60, 2, "sequencer-after-kill");

      uvm_report_info("PASS", "UVM SEQ LOCKGRAB TEST PASSED", UVM_LOW);
      phase.drop_objection(this);
    endtask
  endclass
endpackage

module t;
  import uvm_pkg::*;
  import seq_lockgrab_pkg::*;

  initial run_test("lg_test");
endmodule
