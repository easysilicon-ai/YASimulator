// DESCRIPTION: Verilator: Test transition bins - restart behavior
// This file ONLY is placed into the Public Domain, for any use, without warranty.
// SPDX-FileCopyrightText: 2025 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d:  got=%f exp=%f\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;

  logic [2:0] state;

  covergroup cg;
    cp_state: coverpoint state {
      bins trans_restart = (1 => 2 => 3);  // Should handle restart correctly
    }
  endgroup

  covergroup cg_overlap;
    cp_overlap: coverpoint state {
      bins prefix = (0 => 0 => 1);
      bins repeated = (4 => 4 => 4);
    }
  endgroup

  cg cg_inst = new;
  cg_overlap cg_overlap_inst = new;

  initial begin
    // Sequence: 1, 2, 1, 2, 3
    // This tests restart logic: when we see 1 again while in middle of sequence,
    // we should restart from position 1 (not reset to 0)

    state = 1;  // Start: position = 1
    cg_inst.sample();
    `checkr(cg_inst.get_inst_coverage(), 0.0);

    state = 2;  // Advance: position = 2
    cg_inst.sample();
    `checkr(cg_inst.get_inst_coverage(), 0.0);

    state = 1;  // Restart! Should go to position 1 (not 0)
    cg_inst.sample();
    `checkr(cg_inst.get_inst_coverage(), 0.0);

    state = 2;  // Advance: position = 2
    cg_inst.sample();
    `checkr(cg_inst.get_inst_coverage(), 0.0);

    state = 3;  // Complete! Bin should increment
    cg_inst.sample();
    `checkr(cg_inst.get_inst_coverage(), 100.0);

    // The second and third zero start two overlapping candidates. Only the
    // later candidate completes when the value changes to one.
    state = 0;
    cg_overlap_inst.sample();
    state = 0;
    cg_overlap_inst.sample();
    state = 0;
    cg_overlap_inst.sample();
    state = 1;
    cg_overlap_inst.sample();
    `checkr(cg_overlap_inst.get_inst_coverage(), 50.0);

    // Every length-three window of five consecutive fours is a match.
    repeat (5) begin
      state = 4;
      cg_overlap_inst.sample();
    end
    `checkr(cg_overlap_inst.get_inst_coverage(), 100.0);

    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
