// DESCRIPTION: Verilator: Enum coverpoints use one automatic bin per enumerator
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if (((gotv) - (expv)) > 0.001 || ((gotv) - (expv)) < -0.001) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  typedef enum logic [31:0] {
    Baud9600 = 9600,
    Baud115200 = 115200,
    Baud1500000 = 1500000
  } baud_e;
  typedef enum int {SignedNeg = -1, SignedZero = 0, SignedPos = 1000} signed_e;

  covergroup cg_default with function sample(baud_e baud, bit freq);
    cp_baud: coverpoint baud;
    cp_freq: coverpoint freq;
    baud_freq: cross cp_baud, cp_freq;
  endgroup

  covergroup cg_limited with function sample(baud_e baud, bit freq);
    option.auto_bin_max = 2;
    cp_baud: coverpoint baud;
    cp_freq: coverpoint freq;
    baud_freq: cross cp_baud, cp_freq;
  endgroup

  covergroup cg_ignore with function sample(baud_e baud);
    cp_baud: coverpoint baud {
      ignore_bins excluded = {Baud1500000};
    }
  endgroup

  covergroup cg_signed with function sample(signed_e value);
    cp_value: coverpoint value;
  endgroup

  cg_default default_inst = new;
  cg_limited limited_inst = new;
  cg_ignore ignore_inst = new;
  cg_signed signed_inst = new;

  initial begin
    default_inst.sample(Baud9600, 0);
    default_inst.sample(Baud9600, 1);
    default_inst.sample(Baud115200, 0);
    default_inst.sample(Baud115200, 1);
    default_inst.sample(Baud1500000, 0);
    default_inst.sample(Baud1500000, 1);
    `checkr(default_inst.get_inst_coverage(), 100.0)

    limited_inst.sample(Baud9600, 0);
    limited_inst.sample(Baud9600, 1);
    limited_inst.sample(Baud115200, 0);
    limited_inst.sample(Baud115200, 1);
    limited_inst.sample(Baud1500000, 0);
    limited_inst.sample(Baud1500000, 1);
    `checkr(limited_inst.get_inst_coverage(), 100.0)

    ignore_inst.sample(Baud9600);
    ignore_inst.sample(Baud115200);
    `checkr(ignore_inst.get_inst_coverage(), 100.0)

    signed_inst.sample(SignedNeg);
    signed_inst.sample(SignedZero);
    signed_inst.sample(SignedPos);
    `checkr(signed_inst.get_inst_coverage(), 100.0)

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
