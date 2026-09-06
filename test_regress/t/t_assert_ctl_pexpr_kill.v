// DESCRIPTION: Verilator: $assertkill terminates process-backed concurrent assertions
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)

module t;
  bit clk = 0;
  bit start = 0;
  bit done = 0;
  bit detached_start = 0;
  int target_failures = 0;
  int peer_failures = 0;
  int detached_target_failures = 0;
  int detached_peer_failures = 0;
  int binary_passes = 0;
  int binary_failures = 0;

  always #1 clk = ~clk;

  // The local match item and ranged consequent select the AstPExpr coroutine path. A kill must
  // destroy the live process, rather than merely prevent future root attempts.
  property process_backed;
    int captured;
    @(posedge clk) (start, captured = 1) |-> ##[2:3] (done && captured == 1);
  endproperty

  a_process_backed: assert property (process_backed)
  else target_failures++;

  a_peer: assert property (process_backed)
  else peer_failures++;

  // The finite producer exits after publishing both endpoints, but each
  // endpoint-owned delayed consequent remains an assertion attempt.
  property detached_endpoint;
    int endpoint;
    @(posedge clk) detached_start ##[1:2] (1'b1, endpoint = 1) |->
        ##4 (done && endpoint == 1);
  endproperty

  a_detached_endpoint: assert property (detached_endpoint)
  else detached_target_failures++;

  a_detached_peer: assert property (detached_endpoint)
  else detached_peer_failures++;

  // Both operands remain pending independently.  The binary attempt record is attached to the
  // process registry, so killing the process must also prevent a later bounded/EOS outcome.
  task automatic arm_binary_liveness;
    assert property (@(posedge clk)
                     (s_eventually [1:3] done) iff (s_eventually [1:3] done))
      binary_passes++;
    else binary_failures++;
  endtask

  initial begin
    $asserton;

    // Kill one pending attempt before either eligible endpoint.
    arm_binary_liveness();
    @(negedge clk) start = 1;
    @(negedge clk) begin
      start = 0;
      $assertkill;
      $asserton;
    end
    repeat (4) @(posedge clk);
    #1 begin
      `checkd(target_failures, 0);
      `checkd(peer_failures, 0);
      `checkd(binary_passes, 0);
      `checkd(binary_failures, 0);
    end

    // A second, un-killed attempt proves the action path remains enabled.
    arm_binary_liveness();
    @(negedge clk) start = 1;
    @(negedge clk) start = 0;
    repeat (4) @(posedge clk);
    #1 begin
      `checkd(target_failures, 1);
      `checkd(peer_failures, 1);
      `checkd(binary_passes, 1);
      `checkd(binary_failures, 0);
    end

    // Selective kill terminates only the named assertion's live process. The peer attempt must
    // remain alive and reach its ordinary failure action.
    @(negedge clk) start = 1;
    @(negedge clk) begin
      start = 0;
      $assertkill(0, a_process_backed);
      $asserton(0, a_process_backed);
    end
    repeat (4) @(posedge clk);
    #1 begin
      `checkd(target_failures, 1);
      `checkd(peer_failures, 2);
    end

    // Wait until the producer has published its upper endpoint and exited,
    // then selectively kill the named assertion while both child consequences
    // are still delayed. The peer proves both endpoints otherwise fail.
    @(negedge clk) detached_start = 1;
    @(negedge clk) detached_start = 0;
    @(negedge clk);
    @(negedge clk) begin
      $assertkill(0, a_detached_endpoint);
      $asserton(0, a_detached_endpoint);
    end
    repeat (6) @(posedge clk);
    #1 begin
      `checkd(detached_target_failures, 0);
      `checkd(detached_peer_failures, 2);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
