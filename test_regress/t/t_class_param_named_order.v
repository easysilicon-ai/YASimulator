// DESCRIPTION: Equivalent named and positional class type parameters share a specialization
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class RootSeq;
  virtual function RootSeq clone();
    RootSeq copy = new;
    return copy;
  endfunction
endclass

class BaseSeq #(type A = int, type B = bit, type C = byte, type D = shortint)
    extends RootSeq;
  extern function int clone_cast();
endclass

function int BaseSeq::clone_cast();
  BaseSeq #(A, B, C, D) copy;
  return $cast(copy, this.clone());
endfunction

class ByteSeq extends BaseSeq #(.D(longint), .B(shortint), .A(byte), .C(int));
  virtual function RootSeq clone();
    ByteSeq copy = new;
    return copy;
  endfunction
endclass

module t;
  initial begin
    automatic ByteSeq seq = new;
    `checkd(seq.clone_cast(), 1)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
