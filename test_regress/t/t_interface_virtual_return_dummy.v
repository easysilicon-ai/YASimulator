// DESCRIPTION: Verilator: Methods on never-assigned virtual interface types
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface child_if;
  int value;
endinterface

typedef virtual child_if child_vif_t;

interface parent_if;
  child_if child();

  function child_vif_t get_child();
    return parent_if.child;
  endfunction
endinterface

module t;
  virtual parent_if unused;
  child_vif_t child;

  initial begin
    // Retain the method without assigning an actual interface instance to unused.
    if ($test$plusargs("CALL_UNASSIGNED")) child = unused.get_child();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
