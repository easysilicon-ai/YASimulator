// DESCRIPTION: Verilator: Inherited type parameter in an out-of-class method specialization
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class DefaultItem;
  function int signature(); return 1; endfunction
endclass

class OtherItem;
  function int signature(); return 2; endfunction
endclass

class ConfigDB #(type T = DefaultItem);
  static function bit get(output T out);
    out = new;
    return 1;
  endfunction
endclass

class Base #(type CFG_T = DefaultItem);
endclass

class Mid #(type CFG_T = DefaultItem) extends Base#(CFG_T);
endclass

class Child extends Mid#(.CFG_T(OtherItem));
  int value;
  extern function void read();
endclass

function void Child::read();
  CFG_T cfg;
  if (ConfigDB#(CFG_T)::get(cfg)) value = cfg.signature();
endfunction

module t;
  initial begin
    Child child;
    child = new;
    child.read();
    if (child.value != 2) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
