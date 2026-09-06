// DESCRIPTION: Four-state truth tables emitted by an independent simulator
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module icarus_selftest;
  logic a;
  logic b;
  logic c;
  logic if_true;
  logic if_false;
  logic [1:0] va;
  logic [1:0] vb;
  wire resolved;

  assign resolved = a;
  assign resolved = b;
  assign resolved = c;

  function automatic logic decode(input integer code);
    case (code)
      0: decode = 1'b0;
      1: decode = 1'b1;
      2: decode = 1'bx;
      3: decode = 1'bz;
      default: decode = 1'bx;
    endcase
  endfunction

  function automatic logic [1:0] decode2(input integer code);
    decode2[0] = decode(code % 4);
    decode2[1] = decode((code / 4) % 4);
  endfunction

  integer ia;
  integer ib;
  integer ic;
  integer it;
  integer ifn;
  initial begin
    for (ia = 0; ia < 4; ia++) begin
      a = decode(ia);
      #1 $display("NOT %0d %b", ia, ~a);
      for (ib = 0; ib < 4; ib++) begin
        b = decode(ib);
        #1 $display("BIN %0d %0d %b %b %b", ia, ib, a & b, a | b, a ^ b);
      end
    end
    for (ia = 0; ia < 4; ia++) begin
      a = decode(ia);
      for (it = 0; it < 4; it++) begin
        if_true = decode(it);
        for (ifn = 0; ifn < 4; ifn++) begin
          if_false = decode(ifn);
          #1 $display("COND %0d %0d %0d %b", ia, it, ifn, a ? if_true : if_false);
        end
      end
    end
    for (ia = 0; ia < 4; ia++) begin
      a = decode(ia);
      for (ib = 0; ib < 4; ib++) begin
        b = decode(ib);
        for (ic = 0; ic < 4; ic++) begin
          c = decode(ic);
          #1 $display("RESOLVE %0d %0d %0d %b", ia, ib, ic, resolved);
        end
      end
    end
    for (ia = 0; ia < 16; ia++) begin
      va = decode2(ia);
      for (ib = 0; ib < 16; ib++) begin
        vb = decode2(ib);
        #1 $display("VEC2 %0d %0d %b %b %b", ia, ib, va & vb, va | vb, va ^ vb);
      end
    end
    $finish;
  end
endmodule
