// DESCRIPTION: Verilator: Class RNG produces known values for four-state rand members
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  class item;
    rand logic [31:0] data;
  endclass

  class failing_item;
    rand logic [7:0] data = 8'hxA;
    constraint impossible { data < 0; }
  endclass

  class constrained_item;
    rand logic [7:0] data = 8'hxx;
    constraint fixed_value { data == 8'h5a; }
  endclass

  class sequence_base;
    bit do_not_randomize;
  endclass

  class request_item;
    rand logic [7:0] data = 8'hxx;
  endclass

  class randomize_runner;
    task run;
      sequence_base seq;
      request_item req = new;
      #1;
      if ((seq == null || !seq.do_not_randomize)
          && !req.randomize() with { data == 8'h3c; }) begin
        $stop;
      end
      if (req.data !== 8'h3c) $stop;
    endtask
  endclass

  initial begin
    item object;
    failing_item failing;
    constrained_item constrained;
    randomize_runner runner;
    logic [31:0] changed;
    logic [31:0] previous;
    object = new;
    failing = new;
    constrained = new;
    runner = new;
    object.data = 0;
    changed = 0;
    repeat (32) begin
      previous = object.data;
      if (object.randomize() == 0) $stop;
      if ($isunknown(object.data)) $stop;
      changed |= object.data ^ previous;
    end
    if (changed == 0) $stop;
    if (failing.randomize() != 0) $stop;
    if (failing.data !== 8'hxA) $stop;
    if (constrained.randomize() == 0) $stop;
    if (constrained.data !== 8'h5a) $stop;
    runner.run();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
