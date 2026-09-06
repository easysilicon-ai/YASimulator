// DESCRIPTION: Verilator: Four-state readmem and writemem preserve X/Z
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define STRINGIFY(x) `"x`"

module t;
  logic [3:0] memb[6];
  logic [3:0] memh[6];
  logic [64:0] memw[3];

  initial begin
    $readmemb("t/t_sys_readmem_4state.mem", memb);
    $readmemh("t/t_sys_readmem_4state.mem", memh);
    $readmemh("t/t_sva_fourstate_readmem.mem", memw);
    $writememb({`STRINGIFY(`TEST_OBJ_DIR), "/readmem_b.mem"}, memb);
    $writememh({`STRINGIFY(`TEST_OBJ_DIR), "/readmem_h.mem"}, memh);
    $writememh({`STRINGIFY(`TEST_OBJ_DIR), "/readmem_w.mem"}, memw);

    assert (memb[0] === 4'b0000);
    assert (memb[1] === 4'b0001);
    assert (memb[2] === 4'b000x);
    assert (memb[3] === 4'b000x);
    assert (memb[4] === 4'b000z);
    assert (memb[5] === 4'b000z);
    assert (memh[0] === 4'h0);
    assert (memh[1] === 4'h1);
    assert (memh[2] === 4'hx);
    assert (memh[3] === 4'hx);
    assert (memh[4] === 4'hz);
    assert (memh[5] === 4'hz);
    assert (memw[0] === 65'h1_23456789_abcdef01);
    assert (memw[1] === {1'bx, 64'h23456789_abcdef01});
    assert (memw[2] === {1'bz, 64'h23456789_abcdef01});

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
