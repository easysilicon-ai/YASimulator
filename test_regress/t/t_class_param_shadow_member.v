// DESCRIPTION: Verilator: Verify that 'this.member' inside a class derived
// from a parameterized class binds to the inherited member of the removed
// template's specialization, even when a task-local variable shadows the
// member name.  V3Param used to leave such references dangling so the
// post-param link resolved the bare name to the local variable.
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

class Model;
  int x = 42;
endclass

class ModelSub extends Model;
endclass

class Item;
endclass

class Seq #(type T = Item) extends Item;
endclass

class RegSeq #(type BASE = Seq #(Item)) extends BASE;
  Model model;
  virtual task body();
  endtask
endclass

class UserSeq extends RegSeq;
  virtual task body();
    ModelSub model;  // Shadows the inherited member
    if (!$cast(model, this.model)) $stop;
    if (model == null) $stop;
    if (model.x != 42) $stop;
  endtask
endclass

class UserSeq2 extends RegSeq;
  virtual task body();
    Model model;  // Shadows the inherited member
    #1;  // Also across a coroutine suspension
    model = this.model;
    if (model == null) $stop;
    if (model.x != 42) $stop;
  endtask
endclass

module t;
  initial begin
    RegSeq s;
    UserSeq u;
    UserSeq2 u2;
    ModelSub m;
    u = new;
    u2 = new;
    m = new;
    s = u;
    s.model = m;
    u.body();
    s = u2;
    s.model = m;
    u2.body();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
