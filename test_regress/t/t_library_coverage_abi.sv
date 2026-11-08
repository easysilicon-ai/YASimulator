// DESCRIPTION: Verilator: Library coverage counters use the symbol-table ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface ProjectLink;
  int value = 33;
endinterface

module t;
  ProjectLink link();

  initial begin
    coverage_library::Counter counter;
    coverage_library::ProjectCounter project_counter;
    coverage_library::RandomCounter random_counter;
    counter = new;
    project_counter = new;
    random_counter = new;
    project_counter.link = link;
    #1;
    repeat (3) begin
      if (counter.choose(1) != 11) $stop;
    end
    repeat (2) begin
      if (counter.choose(0) != 22) $stop;
      if (counter.early_case(1) != 31) $stop;
    end
    if (counter.early_case(0) != 41) $stop;
    if (counter.early_loop() != 2) $stop;
    if (project_counter.get_value() != 33) $stop;
    repeat (3) begin
      if (random_counter.randomize() != 1) $stop;
    end
    if (random_counter.pre_calls != 3 || random_counter.post_calls != 3) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
