// DESCRIPTION: Verilator: Dynamic event control retains the event handle it entered with
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface ToggleIf;
  bit request;
  bit acknowledge;
endinterface

module ToggleResponder(ToggleIf bus);
  always @(bus.request) bus.acknowledge = ~bus.acknowledge;
endmodule

class ToggleDriver;
  virtual ToggleIf vif;

  task transact(int count);
    repeat (count) begin
      vif.request = ~vif.request;
      @(vif.acknowledge);
    end
  endtask

  task transact_guarded(int count);
    bit timed_out = 0;
    fork
      begin
        fork
          transact(count);
          begin
            #1 timed_out = 1;
          end
        join_any
        disable fork;
      end
    join_any
    if (timed_out) $stop;
  endtask
endclass

class EventHolder;
  event ev;
  bit alternate;
  bit mixed_woke;
  bit woke;
  bit woke_after_return;

  task wait_once;
    @ev;
    woke = 1;
  endtask

  task wait_unless(bit skip);
    if (skip) return;
    @ev;
    woke_after_return = 1;
  endtask

  task wait_mixed;
    @(ev or posedge alternate);
    mixed_woke = 1;
  endtask

endclass

class IndirectWaiter;
  EventHolder selected;
  bit woke;

  task wait_once;
    @(selected.ev);
    woke = 1;
  endtask
endclass

module t;
  EventHolder h;
  EventHolder replacement_holder;
  IndirectWaiter indirect;
  ToggleDriver driver;
  ToggleIf handshake_if();
  ToggleResponder responder(handshake_if);
  event original_event;
  event replacement_event;
  event scheduler_probe_event;

  initial begin
    h = new;
    h.ev = original_event;

    fork
      begin
        h.wait_once;
      end
      begin
        #1;
        h.ev = replacement_event;
        #1 -> replacement_event;
        #1;
        if (h.woke) begin
          $display("%%Error: blocked event control was retargeted by event assignment");
          $stop;
        end
        -> original_event;
      end
    join

    if (!h.woke) $stop;

    // A named event in a mixed dynamic sensitivity still binds the event object denoted when
    // control is entered.  Keep the checking branch alive after an erroneous early wake so the
    // replacement event cannot produce a false pass.
    h.ev = original_event;
    h.alternate = 0;
    h.mixed_woke = 0;
    fork
      begin
        fork
          h.wait_mixed;
          begin
            #1 h.ev = replacement_event;
            #1 -> replacement_event;
            #1;
            `checkd(h.mixed_woke, 0)
            -> original_event;
          end
        join
      end
      begin
        #100;
        `checkd(h.mixed_woke, 1)
      end
    join_any
    disable fork;
    `checkd(h.mixed_woke, 1)

    h.wait_unless(1);
    if (h.woke_after_return) $stop;
    h.ev = original_event;
    fork
      h.wait_unless(0);
      begin
        #1 -> original_event;
      end
    join
    if (!h.woke_after_return) $stop;

    // An event reached through a runtime-selected class handle belongs to the complex-event
    // statistics bucket, but the event object denoted when the control is entered must remain
    // bound even if the receiver is replaced while the process is suspended.
    replacement_holder = new;
    replacement_holder.ev = replacement_event;
    h.ev = original_event;
    indirect = new;
    indirect.selected = h;
    fork
      indirect.wait_once;
      begin
        #1 indirect.selected = replacement_holder;
        #1 -> original_event;
        repeat (10) #1 -> scheduler_probe_event;
        if (!indirect.woke) begin
          $fatal(1, "blocked class-member event control lost its original event");
        end
      end
      begin
        #100;
        if (!indirect.woke) $fatal(1, "class-member event control timed out");
      end
    join
    if (!indirect.woke) $stop;

    // A task can repeatedly toggle a virtual-interface member and wait for an HDL process to
    // acknowledge it in the same time slot.  Repeating the burst after a delay catches stale
    // dynamic sensitivities that only appear when an established link is reconfigured.
    driver = new;
    driver.vif = handshake_if;
    #1;
    driver.transact(1000);
    #1;
    driver.transact(1000);
    #1;
    driver.transact_guarded(1000);
    #1;
    driver.transact_guarded(1000);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
