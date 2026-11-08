// DESCRIPTION: Verilator: Library waits use a project-independent scheduler ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
`ifdef ADD_PROJECT_WAITER
  int project_rises;
  initial begin
    repeat (3) begin
      @(posedge trigger_library::Waiter::pulse);
      ++project_rises;
    end
  end
`endif
  initial begin
    fork
      trigger_library::Waiter::receive();
      trigger_library::Waiter::count_rises();
      trigger_library::Waiter::count_falls();
    join_none
    for (int i = 0; i < 3; ++i) begin
      #1;
      trigger_library::Waiter::pending.push_back(37 + i * 14);
      trigger_library::Waiter::pulse = 1;
      #1;
      `checkd(trigger_library::Waiter::received.size(), i + 1);
      `checkd(trigger_library::Waiter::received[i], 37 + i * 14);
      `checkd(trigger_library::Waiter::rises, i + 1);
      trigger_library::Waiter::pulse = 0;
      #1;
      `checkd(trigger_library::Waiter::falls, i + 1);
    end
    `checkd(trigger_library::Waiter::pending.size(), 0);
`ifdef ADD_PROJECT_WAITER
    `checkd(project_rises, 3);
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
