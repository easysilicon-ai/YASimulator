// DESCRIPTION: Verilator: Repeated event relayed through a chained virtual interface
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface EventMonIf;
  bit packet_toggle;
  bit [99:0] dummy_toggle;
endinterface

interface EventPortIf;
  EventMonIf if_mon();
  event packet_created;

  function void get_if_mon(output virtual EventMonIf mon_vif);
    mon_vif = if_mon;
  endfunction

  task fire_packet();
    ->packet_created;
  endtask

  always @(packet_created) if_mon.packet_toggle = ~if_mon.packet_toggle;
endinterface

class EventCommon;
  virtual EventPortIf port_vif;
  virtual EventMonIf event_vif;
  event tx_xact_started_e;
  event tx_xact_ended_e;
  int packet_hits;

  function void assign_vif(virtual EventPortIf vif);
    port_vif = vif;
    port_vif.get_if_mon(event_vif);
  endfunction

  // Match the Ethernet monitor-common collector: it observes the same
  // virtual-interface toggle as EventMonitor::source_events, independently.
  task collect_packets();
    forever begin
      @(event_vif.packet_toggle);
      ++packet_hits;
      ->tx_xact_started_e;
      #1;
      ->tx_xact_ended_e;
    end
  endtask
endclass

class EventProxy;
  event notified;
  int num_waiters;
  bit on;

  function void trigger();
    ->notified;
    num_waiters = 0;
    on = 1;
  endfunction

  virtual task wait_trigger();
    ++num_waiters;
    @notified;
  endtask
endclass

`define DUMMY_WATCH(index) forever @(common.event_vif.dummy_toggle[index]);

class EventMonitor;
  EventCommon common;
  EventProxy packet_seen;
  int tx_ended_hits;

  function new();
    packet_seen = new;
  endfunction

  task source_events();
    fork
      `DUMMY_WATCH(0)
      `DUMMY_WATCH(1)
      `DUMMY_WATCH(2)
      `DUMMY_WATCH(3)
      `DUMMY_WATCH(4)
      `DUMMY_WATCH(5)
      `DUMMY_WATCH(6)
      `DUMMY_WATCH(7)
      `DUMMY_WATCH(8)
      `DUMMY_WATCH(9)
      `DUMMY_WATCH(10)
      `DUMMY_WATCH(11)
      `DUMMY_WATCH(12)
      `DUMMY_WATCH(13)
      `DUMMY_WATCH(14)
      `DUMMY_WATCH(15)
      `DUMMY_WATCH(16)
      `DUMMY_WATCH(17)
      `DUMMY_WATCH(18)
      `DUMMY_WATCH(19)
      `DUMMY_WATCH(20)
      `DUMMY_WATCH(21)
      `DUMMY_WATCH(22)
      `DUMMY_WATCH(23)
      `DUMMY_WATCH(24)
      `DUMMY_WATCH(25)
      `DUMMY_WATCH(26)
      `DUMMY_WATCH(27)
      `DUMMY_WATCH(28)
      `DUMMY_WATCH(29)
      `DUMMY_WATCH(30)
      `DUMMY_WATCH(31)
      `DUMMY_WATCH(32)
      `DUMMY_WATCH(33)
      `DUMMY_WATCH(34)
      `DUMMY_WATCH(35)
      `DUMMY_WATCH(36)
      `DUMMY_WATCH(37)
      `DUMMY_WATCH(38)
      `DUMMY_WATCH(39)
      `DUMMY_WATCH(40)
      `DUMMY_WATCH(41)
      `DUMMY_WATCH(42)
      `DUMMY_WATCH(43)
      `DUMMY_WATCH(44)
      `DUMMY_WATCH(45)
      `DUMMY_WATCH(46)
      `DUMMY_WATCH(47)
      `DUMMY_WATCH(48)
      `DUMMY_WATCH(49)
      `DUMMY_WATCH(50)
      `DUMMY_WATCH(51)
      `DUMMY_WATCH(52)
      `DUMMY_WATCH(53)
      `DUMMY_WATCH(54)
      `DUMMY_WATCH(55)
      `DUMMY_WATCH(56)
      `DUMMY_WATCH(57)
      `DUMMY_WATCH(58)
      `DUMMY_WATCH(59)
      `DUMMY_WATCH(60)
      `DUMMY_WATCH(61)
      `DUMMY_WATCH(62)
      `DUMMY_WATCH(63)
      `DUMMY_WATCH(64)
      `DUMMY_WATCH(65)
      `DUMMY_WATCH(66)
      `DUMMY_WATCH(67)
      `DUMMY_WATCH(68)
      `DUMMY_WATCH(69)
      `DUMMY_WATCH(70)
      `DUMMY_WATCH(71)
      `DUMMY_WATCH(72)
      `DUMMY_WATCH(73)
      `DUMMY_WATCH(74)
      `DUMMY_WATCH(75)
      `DUMMY_WATCH(76)
      `DUMMY_WATCH(77)
      `DUMMY_WATCH(78)
      `DUMMY_WATCH(79)
      `DUMMY_WATCH(80)
      `DUMMY_WATCH(81)
      `DUMMY_WATCH(82)
      `DUMMY_WATCH(83)
      `DUMMY_WATCH(84)
      `DUMMY_WATCH(85)
      `DUMMY_WATCH(86)
      `DUMMY_WATCH(87)
      `DUMMY_WATCH(88)
      `DUMMY_WATCH(89)
      `DUMMY_WATCH(90)
      `DUMMY_WATCH(91)
      `DUMMY_WATCH(92)
      `DUMMY_WATCH(93)
      `DUMMY_WATCH(94)
      `DUMMY_WATCH(95)
      `DUMMY_WATCH(96)
      `DUMMY_WATCH(97)
      `DUMMY_WATCH(98)
      `DUMMY_WATCH(99)
      forever begin
        @common.tx_xact_ended_e;
        ++tx_ended_hits;
      end
      forever begin
        @(common.event_vif.packet_toggle);
        packet_seen.trigger();
      end
    join
  endtask

  // Match a UVM component run phase: it returns after spawning the permanent
  // source-events task with join_none.  The nested fork children must remain
  // live after both callers have returned.
  task run();
    fork
      begin
        if (common.port_vif != null) source_events();
      end
      begin
        forever @(common.event_vif.dummy_toggle[99]);
      end
    join_none
  endtask
endclass

// Match the Ethernet agent callback path.  The agent and monitor independently
// wait on monitor.common.tx_xact_ended_e, so the named event must broadcast to
// both dynamic waiters even though they reach it through different class paths.
class EventAgent;
  EventMonitor monitor;
  int tx_ended_hits;

  task source_events();
    forever begin
      @monitor.common.tx_xact_started_e;
      @monitor.common.tx_xact_ended_e;
      ++tx_ended_hits;
    end
  endtask
endclass

`undef DUMMY_WATCH

module t;
  EventPortIf agent0_if();
  EventPortIf agent1_if();
  EventCommon common0;
  EventCommon common1;
  EventMonitor monitor0;
  EventMonitor monitor1;
  EventAgent agent0;
  EventAgent agent1;
  int monitor0_hits = 0;
  int monitor1_hits = 0;

  initial begin
    common0 = new;
    common1 = new;
    monitor0 = new;
    monitor1 = new;
    agent0 = new;
    agent1 = new;
    common0.assign_vif(agent0_if);
    common1.assign_vif(agent1_if);
    monitor0.common = common0;
    monitor1.common = common1;
    agent0.monitor = monitor0;
    agent1.monitor = monitor1;
    fork
      common0.collect_packets();
      common1.collect_packets();
      monitor0.run();
      monitor1.run();
      agent0.source_events();
      agent1.source_events();
    join_none

    // Exercise both interface instances.  A specialized method call must use
    // the virtual-interface value, not the specialization's original scope.
    fork
      begin
        monitor0.packet_seen.wait_trigger();
        ++monitor0_hits;
      end
      begin
        #1 agent0_if.fire_packet();
      end
    join
    #2;

    repeat (3) begin
      fork
        begin
          monitor1.packet_seen.wait_trigger();
          ++monitor1_hits;
        end
        begin
          #1 agent1_if.fire_packet();
        end
      join
      #2;
    end
    `checkd(monitor0_hits, 1);
    `checkd(monitor1_hits, 3);
    `checkd(common0.packet_hits, 1);
    `checkd(common1.packet_hits, 3);
    `checkd(monitor0.tx_ended_hits, 1);
    `checkd(monitor1.tx_ended_hits, 3);
    `checkd(agent0.tx_ended_hits, 1);
    `checkd(agent1.tx_ended_hits, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
