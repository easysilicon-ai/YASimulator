// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2023 Antmicro Ltd
// SPDX-License-Identifier: CC0-1.0

class Cls;
  int f;
  function new(int x);
    f = x;
  endfunction
endclass

class ExtendCls extends Cls;
  function new(int x);
    super.new(x);
  endfunction
endclass

class AnotherExtendCls extends Cls;
  function new(int x);
    super.new(x);
  endfunction
endclass

class ExtendExtendCls extends ExtendCls;
  function new(int x);
    super.new(x);
  endfunction
endclass

class Selector;
  Cls base_value;
  ExtendCls values[$];
  bit first;
  bit second;
  function Cls select();
    return first ? base_value : (second ? values[0] : null);
  endfunction
endclass

module t;
  typedef ExtendCls ExtendCls_t;

  initial begin
    automatic Cls cls1 = null;
    automatic Cls cls2 = null;
    automatic ExtendCls_t ext_cls = null;
    automatic AnotherExtendCls an_ext_cls = null;
    automatic ExtendExtendCls ext_ext_cls = null;
    ExtendCls_t queued[$];
    Selector selector;
    int r;

    cls1 = (cls1 == null) ? cls2 : cls1;
    if (cls1 != null) $stop;

    cls1 = new(1);
    cls1 = (cls1 == null) ? cls2 : cls1;
    if (cls1.f != 1) $stop;

    cls1 = (cls1 != null) ? cls2 : cls1;
    if (cls1 != null) $stop;

    cls1 = new(1);
    cls2 = new(2);
    cls1 = (cls1 != null) ? cls2 : cls1;
    if (cls1.f != 2) $stop;

    cls1 = null;
    cls1 = (ext_cls != null) ? ext_cls : cls2;
    if (cls1.f != 2) $stop;

    ext_cls = new(3);
    cls1 = (ext_cls != null) ? ext_cls : cls2;
    if (cls1.f != 3) $stop;

    ext_ext_cls = new(4);
    an_ext_cls = new(5);
    cls1 = (ext_ext_cls.f != 4) ? ext_ext_cls : an_ext_cls;
    if (cls1.f != 5) $stop;

    ext_cls = new(3);
    r = $random;
    cls1 = r[0] ? ext_cls : null;
    if (cls1 != null && cls1.f != 3) $stop;

    ext_cls = new(3);
    r = $random;
    cls1 = r[0] ? null : ext_cls;
    if (cls1 != null && cls1.f != 3) $stop;

    ext_cls = new(3);
    r = $random;
    cls1 = r[0] ? null : null;
    if (cls1 != null) $stop;

    ext_cls = new(3);
    cls1 = (ext_cls == null) ? null : null;
    if (cls1 != null) $stop;

    // A nested null/derived conditional acquires its base type from the outer context.
    // Its two operands must still be converted to that type before C++'s ?: is emitted.
    queued.push_back(ext_cls);
    selector = new;
    selector.base_value = cls2;
    selector.values.push_back(ext_cls);
    for (int i = 0; i < 4; ++i) begin
      selector.first = i[0];
      selector.second = i[1];
      cls1 = i[0] ? cls2 : (i[1] ? queued[0] : null);
      if (selector.select() != cls1) $stop;
      if (i[0] && cls1 != cls2) $stop;
      if (!i[0] && i[1] && cls1 != ext_cls) $stop;
      if (!i[0] && !i[1] && cls1 != null) $stop;
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
