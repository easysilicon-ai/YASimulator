// DESCRIPTION: Verilator: Library provenance survives preprocessor source locations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`line 1 "shared_source_location.svh" 0
package origin_project;
  class ProjectWorker;
    function int get_value();
      return 7;
    endfunction
  endclass
endpackage

module t;
  initial begin
    origin_library::Worker worker;
    origin_project::ProjectWorker project_worker;
    worker = new;
    project_worker = new;
    `ifndef NO_DELAY
    #1;
    `endif
    if (worker.get_value() != 42) $stop;
    if (project_worker.get_value() != 7) $stop;
    if (origin_library::Registry#(origin_project::ProjectWorker)::echo(project_worker)
        != project_worker) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
