// DESCRIPTION: Verilator: Four-state enum name method
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checks(gotv, expv) do if ((gotv) != (expv)) begin \
  $write("%%Error: %s:%0d: got='%s' exp='%s'\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  typedef enum logic [2:0] {
    IDLE = 3'd0,
    ACTIVE = 3'd3,
    DONE = 3'd7
  } state_t;
  typedef enum logic [31:0] {
    SPARSE_IDLE = 32'h0001_0001,
    SPARSE_ACTIVE = 32'h0002_0002
  } sparse_state_t;

  state_t state;
  sparse_state_t sparse_state;
  string state_name;

  task automatic check_name(input string got, input string expected);
    `checks(got, expected);
  endtask

  initial begin
    state = ACTIVE;
    state_name = state.name();
    `checks(state_name, "ACTIVE");
    check_name(state.name, "ACTIVE");
    $display("known state: %s", state.name());

    state = state_t'(3'bx01);
    state_name = state.name();
    `checks(state_name, "");
    check_name(state.name, "");
    $display("unknown state: '%s'", state.name());

    state = state_t'(3'bz10);
    state_name = state.name();
    `checks(state_name, "");

    sparse_state = SPARSE_ACTIVE;
    check_name(sparse_state.name, "SPARSE_ACTIVE");
    sparse_state = sparse_state_t'(32'hxxxx_xxxx);
    check_name(sparse_state.name, "");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
