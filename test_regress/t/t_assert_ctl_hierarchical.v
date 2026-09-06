// DESCRIPTION: Verilator: Hierarchical assertion-control scope and level selection

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  $stop; \
end while (0)

module ctl_leaf(input bit clk, output int failures = 0);
  a_leaf: assert property (@(posedge clk) 1'b0) else failures++;
endmodule

module ctl_mid(input bit clk, output int mid_failures = 0, output int leaf_failures);
  a_mid: assert property (@(posedge clk) 1'b0) else mid_failures++;
  ctl_leaf u_leaf(.clk, .failures(leaf_failures));
endmodule

module ctl_owner(input bit clk, input bit command, output int owner_failures = 0,
                 output int leaf_failures);
  a_owner: assert property (@(posedge clk) 1'b0) else owner_failures++;
  ctl_leaf u_leaf(.clk, .failures(leaf_failures));

  // This relative name must be resolved from each inlined instance, not from the design top.
  always @(posedge command) $assertoff(1, u_leaf);
endmodule

module t;
  bit clk = 0;
  bit local_command = 0;
  int level;
  int u0_mid;
  int u0_leaf;
  int u1_mid;
  int u1_leaf;
  int gen_failures[2];
  int gen0_before;
  int gen1_before;
  int owner_failures;
  int owner_leaf_failures;
  int owner_before;
  int owner_leaf_before;
  int directive_select;
  int u0_mid_before;
  int u0_leaf_before;
  int u1_mid_before;
  int u1_leaf_before;

  always #1 clk = ~clk;

  ctl_mid u0(.clk, .mid_failures(u0_mid), .leaf_failures(u0_leaf));
  ctl_mid u1(.clk, .mid_failures(u1_mid), .leaf_failures(u1_leaf));
  ctl_owner u_owner(.clk, .command(local_command), .owner_failures,
                    .leaf_failures(owner_leaf_failures));
  for (genvar i = 0; i < 2; ++i) begin : g
    ctl_leaf u_gen(.clk, .failures(gen_failures[i]));
  end

  initial begin
    $asserton;

    // A runtime level of one affects u0 itself, but not its child.
    level = 1;
    $assertoff(level, u0);
    repeat (2) @(negedge clk);
    `checkd(u0_mid, 0);
    `checkd(u0_leaf, 2);
    `checkd(u1_mid, 2);
    `checkd(u1_leaf, 2);

    // Level two includes exactly one child hierarchy level.
    $asserton(1, u0);
    $assertoff(2, u0);
    repeat (2) @(negedge clk);
    `checkd(u0_mid, 0);
    `checkd(u0_leaf, 2);
    `checkd(u1_mid, 4);
    `checkd(u1_leaf, 4);

    // An exact hierarchical assertion identifier does not affect its module peer.
    $asserton(0, u0);
    $assertoff(0, u0.u_leaf.a_leaf);
    repeat (2) @(negedge clk);
    `checkd(u0_mid, 2);
    `checkd(u0_leaf, 2);
    `checkd(u1_mid, 6);
    `checkd(u1_leaf, 6);

    // An absolute scope name with level zero controls its complete subtree.
    $asserton(0, u0.u_leaf.a_leaf);
    $assertoff(0, t.u1);
    repeat (2) @(negedge clk);
    `checkd(u0_mid, 4);
    `checkd(u0_leaf, 4);
    `checkd(u1_mid, 6);
    `checkd(u1_leaf, 6);

    $asserton;
    @(negedge clk);
    `checkd(u0_mid, 5);
    `checkd(u0_leaf, 5);
    `checkd(u1_mid, 7);
    `checkd(u1_leaf, 7);

    // Encoded generate-array names are resolved as their source-level hierarchy names.
    gen0_before = gen_failures[0];
    gen1_before = gen_failures[1];
    $assertoff(0, g[0].u_gen);
    repeat (2) @(negedge clk);
    `checkd(gen_failures[0], gen0_before);
    `checkd(gen_failures[1], gen1_before + 2);
    $asserton(0, g[0].u_gen);

    // A control statement in a child resolves relative targets from that child instance.
    owner_before = owner_failures;
    owner_leaf_before = owner_leaf_failures;
    @(negedge clk) local_command = 1;
    repeat (2) @(negedge clk);
    `checkd(owner_failures, owner_before + 3);
    `checkd(owner_leaf_failures, owner_leaf_before + 1);
    $asserton(1, u_owner.u_leaf);

    // A runtime directive mask must survive hierarchy lowering. A cover-only mask leaves the
    // assert directives in u0 enabled; an assert mask then disables u0 itself at level one.
    $asserton;
    u0_mid_before = u0_mid;
    u0_leaf_before = u0_leaf;
    u1_mid_before = u1_mid;
    u1_leaf_before = u1_leaf;
    directive_select = 2;
    $assertcontrol(4, 1, directive_select, 1, u0);
    @(negedge clk);
    `checkd(u0_mid, u0_mid_before + 1);
    `checkd(u0_leaf, u0_leaf_before + 1);
    `checkd(u1_mid, u1_mid_before + 1);
    `checkd(u1_leaf, u1_leaf_before + 1);
    directive_select = 1;
    $assertcontrol(4, 1, directive_select, 1, u0);
    @(negedge clk);
    `checkd(u0_mid, u0_mid_before + 1);
    `checkd(u0_leaf, u0_leaf_before + 2);
    `checkd(u1_mid, u1_mid_before + 2);
    `checkd(u1_leaf, u1_leaf_before + 2);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
