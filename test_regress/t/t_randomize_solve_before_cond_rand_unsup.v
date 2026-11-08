// DESCRIPTION: Verilator: Unsupported randomized conditional solve-before
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

class item;
  rand bit enable_order;
  rand int values[2];

  constraint order_c {
    foreach (values[i]) {
      if (enable_order) {
        solve values[0] before values[i];
      }
    }
  }
endclass

module t;
  item obj = new;

  initial begin
    void'(obj.randomize());
  end
endmodule
