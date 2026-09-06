// DESCRIPTION: Verilator: IEEE 1800 deferred assertion flushing tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  event resume_sva_010;
  bit waiting_sva_010 = 0;
  int seen_009 = 0;
  int seen_010 = 0;
  int seen_012 = 0;
  int seen_snapshot = 0;
  int seen_kill = 0;
  int snapshot_source = 7;

  function void fail_sva_009;
    seen_009++;
  endfunction

  function void fail_sva_012;
    seen_012++;
  endfunction

  function void fail_sva_010;
    seen_010++;
  endfunction

  function void record_snapshot(input int value);
    seen_snapshot = value;
  endfunction

  function void fail_kill;
    seen_kill++;
  endfunction

  initial begin
    // SVA-009: Reexecuting the same deferred assertion in one process without
    // reaching a flush point queues one independent report per execution.
    repeat (2) begin
      a_sva_009: assert #0 (1'b0)
        $error("SVA-009 false assertion passed");
      else fail_sva_009();
    end

    // SVA-012: Disabling a specific deferred assertion cancels its pending
    // report before the observed-region action executes.
    begin : block_sva_012
      a_sva_012: assert #0 (1'b0)
        $error("SVA-012 false assertion passed");
      else fail_sva_012();
      disable a_sva_012;
    end


    // A deferred action's by-value arguments are evaluated when the assertion
    // executes.  Later Active-region writes must not change the saved value.
    a_snapshot: assert #0 (1'b0) $error("snapshot assertion unexpectedly passed");
    else record_snapshot(snapshot_source);
    snapshot_source = 99;

    // Kill only pending observed-deferred assume reports.  Other assertion
    // directives queued above remain live.
    a_kill: assume #0 (1'b0) $error("kill assertion unexpectedly passed");
    else fail_kill();
    $assertcontrol(5, 4, 4);

    #1;
    $display("SVA-009 reports=%0d SVA-010 reports=%0d SVA-012 reports=%0d snapshot=%0d kill=%0d",
             seen_009, seen_010, seen_012, seen_snapshot, seen_kill);
    `checkd(seen_kill, 0);
    `checkd(seen_snapshot, 7);
    `checkd(seen_012, 0);
    `checkd(seen_010, 0);
    `checkd(seen_009, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end


  initial begin
    // SVA-010: Resumption after an event-control suspension is a flush point
    // before the Observed region, so this pending report must be discarded.
    a_sva_010: assert #0 (1'b0) $error("SVA-010 false assertion passed");
    else fail_sva_010();
    waiting_sva_010 = 1'b1;
    @(resume_sva_010);
  end

  initial begin
    wait (waiting_sva_010);
    -> resume_sva_010;
  end
endmodule
