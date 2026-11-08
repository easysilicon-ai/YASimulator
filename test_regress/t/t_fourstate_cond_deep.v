// DESCRIPTION: Verilator: Deep four-state conditional lowering stays linear
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [79:0] select;
  logic [23:0] wide_select;
  wire [7:0] result =
      select[79] ? 8'h4f :
      select[78] ? 8'h4e :
      select[77] ? 8'h4d :
      select[76] ? 8'h4c :
      select[75] ? 8'h4b :
      select[74] ? 8'h4a :
      select[73] ? 8'h49 :
      select[72] ? 8'h48 :
      select[71] ? 8'h47 :
      select[70] ? 8'h46 :
      select[69] ? 8'h45 :
      select[68] ? 8'h44 :
      select[67] ? 8'h43 :
      select[66] ? 8'h42 :
      select[65] ? 8'h41 :
      select[64] ? 8'h40 :
      select[63] ? 8'h3f :
      select[62] ? 8'h3e :
      select[61] ? 8'h3d :
      select[60] ? 8'h3c :
      select[59] ? 8'h3b :
      select[58] ? 8'h3a :
      select[57] ? 8'h39 :
      select[56] ? 8'h38 :
      select[55] ? 8'h37 :
      select[54] ? 8'h36 :
      select[53] ? 8'h35 :
      select[52] ? 8'h34 :
      select[51] ? 8'h33 :
      select[50] ? 8'h32 :
      select[49] ? 8'h31 :
      select[48] ? 8'h30 :
      select[47] ? 8'h2f :
      select[46] ? 8'h2e :
      select[45] ? 8'h2d :
      select[44] ? 8'h2c :
      select[43] ? 8'h2b :
      select[42] ? 8'h2a :
      select[41] ? 8'h29 :
      select[40] ? 8'h28 :
      select[39] ? 8'h27 :
      select[38] ? 8'h26 :
      select[37] ? 8'h25 :
      select[36] ? 8'h24 :
      select[35] ? 8'h23 :
      select[34] ? 8'h22 :
      select[33] ? 8'h21 :
      select[32] ? 8'h20 :
      select[31] ? 8'h1f :
      select[30] ? 8'h1e :
      select[29] ? 8'h1d :
      select[28] ? 8'h1c :
      select[27] ? 8'h1b :
      select[26] ? 8'h1a :
      select[25] ? 8'h19 :
      select[24] ? 8'h18 :
      select[23] ? 8'h17 :
      select[22] ? 8'h16 :
      select[21] ? 8'h15 :
      select[20] ? 8'h14 :
      select[19] ? 8'h13 :
      select[18] ? 8'h12 :
      select[17] ? 8'h11 :
      select[16] ? 8'h10 :
      select[15] ? 8'h0f :
      select[14] ? 8'h0e :
      select[13] ? 8'h0d :
      select[12] ? 8'h0c :
      select[11] ? 8'h0b :
      select[10] ? 8'h0a :
      select[9] ? 8'h09 :
      select[8] ? 8'h08 :
      select[7] ? 8'h07 :
      select[6] ? 8'h06 :
      select[5] ? 8'h05 :
      select[4] ? 8'h04 :
      select[3] ? 8'h03 :
      select[2] ? 8'h02 :
      select[1] ? 8'h01 :
      select[0] ? 8'h00 :
      8'ha5;

  // Keep this result wider than one host word.  V3Expand turns the conditional temporaries into
  // word assignments; V3Subst must not recursively clone their already-expanded RHS trees.
  wire [255:0] wide_result =
      wide_select[23] ? 256'd23 :
      wide_select[22] ? 256'd22 :
      wide_select[21] ? 256'd21 :
      wide_select[20] ? 256'd20 :
      wide_select[19] ? 256'd19 :
      wide_select[18] ? 256'd18 :
      wide_select[17] ? 256'd17 :
      wide_select[16] ? 256'd16 :
      wide_select[15] ? 256'd15 :
      wide_select[14] ? 256'd14 :
      wide_select[13] ? 256'd13 :
      wide_select[12] ? 256'd12 :
      wide_select[11] ? 256'd11 :
      wide_select[10] ? 256'd10 :
      wide_select[9] ? 256'd9 :
      wide_select[8] ? 256'd8 :
      wide_select[7] ? 256'd7 :
      wide_select[6] ? 256'd6 :
      wide_select[5] ? 256'd5 :
      wide_select[4] ? 256'd4 :
      wide_select[3] ? 256'd3 :
      wide_select[2] ? 256'd2 :
      wide_select[1] ? 256'd1 :
      wide_select[0] ? 256'd0 :
      256'hfeed_face_cafe_beef_dead_beef_0123_4567;

  // V3Unknown builds the value, known-false, and unknown forms of this chain.  Keep the chain
  // deep enough to catch accidental exponential cloning of its left-associated AST.
  wire logical_chain =
      select[23] && select[22] && select[21] && select[20]
      && select[19] && select[18] && select[17] && select[16]
      && select[15] && select[14] && select[13] && select[12]
      && select[11] && select[10] && select[9] && select[8]
      && select[7] && select[6] && select[5] && select[4]
      && select[3] && select[2] && select[1] && select[0];

  task automatic check(input logic [7:0] expected);
    if (result !== expected) begin
      $write("%%Error: got=%b exp=%b\n", result, expected);
      $stop;
    end
  endtask

  initial begin
    select = '0;
    wide_select = '0;
    #1;
    check(8'ha5);
    if (wide_result !== 256'hfeed_face_cafe_beef_dead_beef_0123_4567) $stop;

    wide_select[17] = 1'b1;
    #1;
    if (wide_result !== 256'd17) $stop;

    select[42] = 1'b1;
    #1;
    check(8'h2a);

    select[42] = 1'bx;
    #1;
    check(8'bx010_xxxx);

    select[23:0] = '1;
    #1;
    if (logical_chain !== 1'b1) $stop;
    select[7] = 1'bx;
    #1;
    if (logical_chain !== 1'bx) $stop;
    select[12] = 1'b0;
    #1;
    if (logical_chain !== 1'b0) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
