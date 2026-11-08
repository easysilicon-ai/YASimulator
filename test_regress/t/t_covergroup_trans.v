// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Test transition bins: simple 2-value, 3-value sequences, array bins,
// and multi-value items in transition steps.

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d:  got=%f exp=%f\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  logic [2:0] state;
  bit tag;
  typedef enum logic [2:0] {IDLE, LOAD_A, LOAD_B, PREPARE, COMPUTE, OUTPUT, DONE} state_e;
  state_e enum_state;

  covergroup cg;
    // Simple 2-value transitions
    cp_trans2: coverpoint state {
      bins trans1 = (0 => 1); bins trans2 = (1 => 2); bins trans3 = (2 => 3);
    }
    // 3-value sequence transitions
    cp_trans3: coverpoint state {
      bins seq_a = (0 => 1 => 2); bins seq_b = (2 => 3 => 4);
    }
    // Array bins: creates a separate bin per listed transition
    cp_array: coverpoint state {
      bins arr[] = (0 => 1), (1 => 2), (2 => 3);
    }
    cp_sized_array: coverpoint state {
      bins grouped[2] = (0 => 1), (1 => 2), (2 => 3);
    }
    cp_alternatives: coverpoint state {
      bins same_twice = (0 => 1), (0 => 1);
      bins sequence_twice = (0 => 1 => 2), (0 => 1 => 2);
    }
    cp_crossed: coverpoint state {
      bins duplicated[] = (0 => 1), (0 => 1);
    }
    cp_tag: coverpoint tag {
      bins selected = {1};
    }
    cx_transition: cross cp_crossed, cp_tag;
    // Multi-value item (comma list) in transition: matches 1 or 2 in second step
    cp_multi_item: coverpoint state {
      bins multi = (0 => 1, 2);  // second element is a two-value list
    }
  endgroup

  // Coverpoint mixing a transition bin and a value-array bin: both route through the
  // VlCoverpoint runtime (the value array reports indexed as vals[0]..vals[N-1], like every
  // other array bin; the transition records into its own runtime bin).
  covergroup cg_array;
    cp_mix: coverpoint state {
      bins tr = (0 => 1);
      bins vals[] = {2, [4:5]};  // discrete + range elements
    }
  endgroup

  covergroup cg_enum;
    cp_enum: coverpoint enum_state {
      // A single-element concatenation is a legal transition value expression.
      bins idle_to_load_a = ({IDLE} => {LOAD_A});
      bins load_a_to_load_b = (LOAD_A => LOAD_B);
    }
  endgroup

  cg cg_inst = new;
  cg_array cg_array_inst = new;
  cg_enum cg_enum_inst = new;

  initial begin
    // Drive sequence 0->1->2->3->4 which hits all bins
    tag = 1;
    state = 0;
    `checkr(cg_inst.get_inst_coverage(), 0.0);
    cg_inst.sample();
    state = 1;
    cg_inst.sample();  // 0=>1: trans1, seq_a pos1, arr[0=>1], multi
    state = 2;
    cg_inst.sample();  // 1=>2: trans2, seq_a done, arr[1=>2]
    state = 3;
    cg_inst.sample();  // 2=>3: trans3, seq_b pos1, arr[2=>3]
    state = 4;
    cg_inst.sample();  // 3=>4: seq_b done
    `checkr(cg_inst.get_inst_coverage(), 100.0);

    // cg_array: exercise the mixed transition + value-array coverpoint
    state = 0; cg_array_inst.sample();
    state = 1; cg_array_inst.sample();  // 0=>1: tr
    state = 2; cg_array_inst.sample();  // vals
    state = 3; cg_array_inst.sample();  // vals

    enum_state = IDLE;
    cg_enum_inst.sample();
    enum_state = LOAD_A;
    cg_enum_inst.sample();
    enum_state = LOAD_B;
    cg_enum_inst.sample();
    `checkr(cg_enum_inst.get_inst_coverage(), 100.0);

    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
