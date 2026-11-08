// DESCRIPTION: Verilator: Mutable named-event controls bind on each entry
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class FieldHolder;
  event ev;
endclass
class ReceiverHolder;
  event ev;
endclass
interface EventPort;
  event ev;
endinterface
module ModuleMutable(output bit done);
  int hits = 0;
  typedef event event_t;
  event_t selected;
  event original, replacement;
  always @(selected) hits++;
  initial begin
    original = selected;
    #1 -> selected;
    #1 selected = replacement;
    #1 -> original;
    #1 -> selected;
    #1;
    if (hits != 3) $fatal(1, "ModuleMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module ArrayMutable(output bit done);
  int hits = 0;
  event selected[2];
  event original, replacement;
  always @(selected[0]) hits++;
  initial begin
    original = selected[0];
    #1 -> selected[0];
    #1 selected[0] = replacement;
    #1 -> original;
    #1 -> selected[0];
    #1;
    if (hits != 3) $fatal(1, "ArrayMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module ClassFieldMutable(output bit done);
  int hits = 0;
  FieldHolder h;
  event original, replacement;
  always @(h.ev) hits++;
  initial begin
    h = new;
    original = h.ev;
    #1 -> h.ev;
    #1 h.ev = replacement;
    #1 -> original;
    #1 -> h.ev;
    #1;
    if (hits != 3) $fatal(1, "ClassFieldMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module ClassReceiverMutable(output bit done);
  int hits = 0;
  ReceiverHolder h, replacement;
  event original;
  always @(h.ev) hits++;
  initial begin
    h = new;
    replacement = new;
    original = h.ev;
    #1 -> h.ev;
    #1 h = replacement;
    #1 -> original;
    #1 -> h.ev;
    #1;
    if (hits != 3) $fatal(1, "ClassReceiverMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module VirtualReceiverMutable(output bit done);
  int hits = 0;
  EventPort a();
  EventPort b();
  virtual EventPort vif;
  event original;
  always @(vif.ev) hits++;
  initial begin
    vif = a;
    original = vif.ev;
    #1 -> vif.ev;
    #1 vif = b;
    #1 -> original;
    #1 -> vif.ev;
    #1;
    if (hits != 3) $fatal(1, "VirtualReceiverMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module RefMutable(output bit done);
  int hits = 0;
  event selected, original, replacement;
  task automatic retarget(ref event target, input event source);
    target = source;
  endtask
  always @(selected) hits++;
  initial begin
    original = selected;
    #1 -> selected;
    #1 retarget(selected, replacement);
    #1 -> original;
    #1 -> selected;
    #1;
    if (hits != 3) $fatal(1, "RefMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module ExplicitMutable(output bit done);
  int hits = 0;
  event selected, original, replacement;
  initial forever begin
    @selected;
    hits++;
  end
  initial begin
    original = selected;
    #1 -> selected;
    #1 selected = replacement;
    #1 -> original;
    #1 -> selected;
    #1;
    if (hits != 3) $fatal(1, "ExplicitMutable hits=%0d expected=3", hits);
    done = 1;
  end

endmodule

module IndexMutable(output bit done);
  event storage[2];
  int index_value = 0;
  int hits = 0;
  always @(storage[index_value]) hits++;
  initial begin
    #1 -> storage[0];
    #1 index_value = 1;
    #1 -> storage[1];
    #1;
    if (hits != 1) $fatal(1, "IndexMutable retargeted an active wait");
    -> storage[0];
    #1 -> storage[1];
    #1;
    if (hits != 3) $fatal(1, "IndexMutable hits=%0d expected=3", hits);
    done = 1;
  end
endmodule

module MixedMutable(output bit done);
  event selected, original, replacement;
  bit clk;
  int hits = 0;
  always @(selected or posedge clk) hits++;
  initial begin
    original = selected;
    #1 -> selected;
    #1 selected = replacement;
    #1 -> original;
    #1 -> replacement;
    #1 clk = 1;
    #1 -> original;
    #1 clk = 0;
    #1 -> replacement;
    #1;
    if (hits != 5) $fatal(1, "MixedMutable hits=%0d expected=5", hits);
    done = 1;
  end
endmodule

module StableControl(output bit done);
  event fixed_event;
  int hits = 0;
  always @(fixed_event) hits++;
  initial begin
    #1 -> fixed_event;
    #1 -> fixed_event;
    #1 -> fixed_event;
    #1;
    if (hits != 3) $fatal(1, "StableControl hits=%0d expected=3", hits);
    done = 1;
  end
endmodule
module t;
  bit [9:0] done;
  ModuleMutable u0(done[0]);
  ArrayMutable u1(done[1]);
  ClassFieldMutable u2(done[2]);
  ClassReceiverMutable u3(done[3]);
  VirtualReceiverMutable u4(done[4]);
  RefMutable u5(done[5]);
  ExplicitMutable u6(done[6]);
  IndexMutable u7(done[7]);
  MixedMutable u8(done[8]);
  StableControl u9(done[9]);
  initial begin
    wait (&done);
    $display("EVENT_HANDLE_REARM_ORACLE_PASS providers=10");
    $display("*-* All Finished *-*");
    $finish;
  end
  initial begin
    #20;
    $fatal(1, "Event handle oracle timed out done=%b", done);
  end
endmodule
