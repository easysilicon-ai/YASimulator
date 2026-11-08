// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

interface chandle_if;
  chandle value;
endinterface

module t(output bit is_null);
  chandle_if intf ();
  virtual chandle_if vif = intf;

  always_comb is_null = intf.value == null;

  initial begin
    vif.value = null;
    $finish;
  end
endmodule
