// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain, for
// any use, without warranty, 2026 by Wilson Snyder.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  typedef enum bit [2:0] {
    STATE_IDLE = 3'b001,
    STATE_RUN = 3'b010,
    STATE_DONE = 3'b100
  } state_e;

  state_e state;
  logic [2:0] raw_state;

  covergroup cg_values;
    cp: coverpoint state {
      bins valid_values = {STATE_IDLE, STATE_RUN, STATE_DONE};
      bins invalid_zero = {0};
      ignore_bins invalid_hole = {3};
      illegal_bins invalid_high = {7};
      wildcard bins valid_wildcard = {3'b0??};
    }
  endgroup

  covergroup cg_ranges;
    cp: coverpoint state {
      bins valid_range = {[STATE_IDLE : STATE_DONE]};
      bins invalid_left[] = {[0 : STATE_IDLE]};
      bins invalid_right[] = {[STATE_DONE : 7]};
    }
  endgroup

  covergroup cg_cast;
    cp: coverpoint state_e'(raw_state) {
      bins invalid_cast[] = {[0 : STATE_IDLE]};
    }
  endgroup

  cg_values cg_values_inst = new;
  cg_ranges cg_ranges_inst = new;
  cg_cast cg_cast_inst = new;
endmodule
