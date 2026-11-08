// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2020 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Base;
endclass
class BasedA extends Base;
endclass
class BasedB extends Base;
  static function BasedB getBasedB(bit getNull);
    BasedB b = new;
    return getNull ? null : b;
  endfunction
endclass

module t;
  int i;
  int a;
  int ao;

  Base b;
  Base bo;
  BasedA ba;
  BasedA bao;
  BasedB bb;
  BasedB bbo;
  BasedB bb_queue[$];
  BasedB bb_array[];
  BasedB bb_assoc[int];

  // verilator lint_off CASTCONST

  task automatic cast_assoc_in_fork;
    BasedB local_derived = new;
    Base local_b = local_derived;
    BasedB local_assoc[int];
    fork
      begin
        i = $cast(local_assoc[0], local_b);
        if (i != 1 || local_assoc[0] == null) $stop;
      end
    join_none
    #1;
  endtask

  initial begin
    a = 1234;
    i = $cast(ao, a);
    if (i != 1) $stop;
    if (ao != 1234) $stop;

    a = 12345;
    $cast(ao, a);
    if (ao != 12345) $stop;

    i = $cast(ao, 2.1 * 3.7);
    if (i != 1) $stop;
    if (ao != 8) $stop;

    i = $cast(bo, null);
    if (i != 1) $stop;
    if (bo != null) $stop;

    ba = new;
    b = ba;
    i = $cast(bao, b);
    if (i != 1) $stop;
    if (b != ba) $stop;

    bb = new;
    b = bb;
    i = $cast(bbo, b);
    if (i != 1) $stop;
    if (b != bb) $stop;

    bb = null;
    b = bb;
    i = $cast(bbo, b);
    if (i != 1) $stop;
    if (b != bb) $stop;

    bb = BasedB::getBasedB(1);
    b = bb;
    i = $cast(bbo, b);
    if (i != 1) $stop;
    if (b != bb) $stop;

    bb = new;
    b = bb;
    bao = ba;
    i = $cast(bao, b);
    if (i != 0) $stop;
    if (bao != ba) $stop;  // Unchanged
    void'($cast(bao, b));  // Ok as is function

    // A container element is a writable $cast destination.  In particular,
    // the generated C++ accessor must return a non-const reference.
    bb_queue.push_back(null);
    i = $cast(bb_queue[0], b);
    if (i != 1 || bb_queue[0] != bb) $stop;
    bb_array = new[1];
    i = $cast(bb_array[0], b);
    if (i != 1 || bb_array[0] != bb) $stop;
    i = $cast(bb_assoc[0], b);
    if (i != 1 || bb_assoc[0] != bb) $stop;
    cast_assoc_in_fork();

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
