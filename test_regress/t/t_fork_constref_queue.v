// DESCRIPTION: Verilator: const ref queue captured by a taskified fork
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package p;
  class worker;
    virtual task consume(int value);
      #1;
      if (value < 0) $stop;
    endtask

    virtual task process(const ref int registers[$]);
    fork : isolation_fork
      begin
        foreach (registers[i]) begin
          automatic int reg_value = registers[i];
          fork
            consume(reg_value);
          join_none
        end
        wait fork;
      end
    join
    endtask
  endclass
endpackage

module t;
  initial begin
    p::worker obj;
    int values[$];
    obj = new;
    values.push_back(1);
    values.push_back(2);
    obj.process(values);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
