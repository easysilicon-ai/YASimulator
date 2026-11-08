// DESCRIPTION: Verilator: Four-state wide equality logical chains lower linearly
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [65:0] codegroup[20];
  logic matched;

  always_comb begin
    matched = ((codegroup[0] == 66'h0 || codegroup[0] == 66'hz)
               && (codegroup[1] == 66'h0 || codegroup[1] == 66'hz)
               && (codegroup[2] == 66'h0 || codegroup[2] == 66'hz)
               && (codegroup[3] == 66'h0 || codegroup[3] == 66'hz)
               && (codegroup[4] == 66'h0 || codegroup[4] == 66'hz)
               && (codegroup[5] == 66'h0 || codegroup[5] == 66'hz)
               && (codegroup[6] == 66'h0 || codegroup[6] == 66'hz)
               && (codegroup[7] == 66'h0 || codegroup[7] == 66'hz)
               && (codegroup[8] == 66'h0 || codegroup[8] == 66'hz)
               && (codegroup[9] == 66'h0 || codegroup[9] == 66'hz)
               && (codegroup[10] == 66'h0 || codegroup[10] == 66'hz)
               && (codegroup[11] == 66'h0 || codegroup[11] == 66'hz)
               && (codegroup[12] == 66'h0 || codegroup[12] == 66'hz)
               && (codegroup[13] == 66'h0 || codegroup[13] == 66'hz)
               && (codegroup[14] == 66'h0 || codegroup[14] == 66'hz)
               && (codegroup[15] == 66'h0 || codegroup[15] == 66'hz)
               && (codegroup[16] == 66'h0 || codegroup[16] == 66'hz)
               && (codegroup[17] == 66'h0 || codegroup[17] == 66'hz)
               && (codegroup[18] == 66'h0 || codegroup[18] == 66'hz)
               && (codegroup[19] == 66'h0 || codegroup[19] == 66'hz));
  end

  initial begin
    codegroup = '{default: '0};
    #1;
    if (matched !== 1'b1) $stop;
    codegroup[7] = 'z;
    #1;
    if (matched !== 1'bx) $stop;
    codegroup[7] = '1;
    #1;
    if (matched !== 1'bx) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
