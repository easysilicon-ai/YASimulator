// DESCRIPTION: Verilator: IEEE 1800 SVA directive/control matrix B tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module procedural_sva_b (
    input clk,
    input rst
);
  int hit143 = 0;
  int pass144 = 0;
  int fail144 = 0;
  int pass144_delay = 0;
  int fail144_delay = 0;
  int unused144 = 0;

  // SVA-143: A procedural concurrent assertion creates one attempt per execution.
  always @(posedge clk) begin
    assert property (1'b1) hit143++;
    else $error("SVA-143 procedural assertion failed");
  end

  // SVA-144: Each procedural assertion activation captures its automatic argument.
  task automatic arm144(input bit arg);
    assert property (@(posedge clk) arg)
      pass144++;
    else
      fail144++;
  endtask

  task automatic unused_arm144(input bit arg);
    assert property (@(posedge clk) arg)
      unused144++;
    else
      unused144++;
  endtask

  task automatic arm_delay144(input bit arg);
    assert property (@(posedge clk) 1'b1 |-> ##1 arg)
      pass144_delay++;
    else
      fail144_delay++;
  endtask

  initial begin
    arm144(1'b1);
    arm144(1'b0);
    arm_delay144(1'b1);
    arm_delay144(1'b0);
  end

  // SVA-145: Same-slot activity around procedural attempts must not duplicate reports.
  always @(negedge clk) begin
    bit glitch;
    glitch = 0;
    glitch = 1;
    glitch = 0;
    assert property (!glitch)
    else $error("SVA-145 glitch handling failed");
  end
endmodule

module t;
  bit clk = 0;
  int cyc = 0;
  bit a = 0;
  bit b = 0;
  bit abort_async = 0;
  bit abort_sync = 0;
  bit rst = 1;
  int hit124 = 0;
  int hit125 = 0;
  int hit136 = 0;
  int hit142 = 0;
  int hit146 = 0;
  int vac147 = 0;
  int nonvac147 = 0;
  int fail147 = 0;
  int hit148 = 0;
  int hit149 = 0;
  int hit152 = 0;

  always #1 clk = ~clk;

  default clocking cb @(posedge clk);
    input a;
    input b;
  endclocking
  default disable iff (rst);

  procedural_sva_b u_procedural (.clk(clk), .rst(rst));

  sequence seq_sva136;
    a ##2 b;
  endsequence

  property prop_sva136;
    seq_sva136;
  endproperty

  // SVA-124: Asynchronous accept/reject operators are active between clocks.
  a_sva124: assert property (@(posedge clk) disable iff (rst)
                            accept_on(abort_async) (a |-> ##2 b))
    hit124++;
  else $error("SVA-124 async accept failed");

  // SVA-125: Synchronous accept/reject conditions are sampled on the assertion clock.
  a_sva125: assert property (@(posedge clk) disable iff (rst)
                            sync_accept_on(abort_sync) (a |-> ##2 b))
    hit125++;
  else $error("SVA-125 sync accept failed");

  // SVA-136: The outer clock flows into unclocked nested declarations.
  c_sva136: cover property (@(posedge clk) disable iff (rst) prop_sva136) hit136++;

  // SVA-142: Assert, assume, cover, and restrict share the property form.
  a_sva142: assert property (@(posedge clk) disable iff (rst) 1'b1)
    hit142++;
  else $error("SVA-142 assert failed");
  m_sva142: assume property (@(posedge clk) disable iff (rst) 1'b1)
  else $error("SVA-142 assume failed");
  c_sva142: cover property (@(posedge clk) disable iff (rst) 1'b1);
  restrict property (@(posedge clk) disable iff (rst) 1'b1);

  // SVA-146: Sampled-value functions infer the enclosing procedural clock.
  always @(posedge clk) begin
    if (!rst && $rose(a)) hit146++;
  end

  // SVA-147: Count vacuous pass, nonvacuous pass, and failure separately.
  a_sva147_v: assert property (@(posedge clk) disable iff (rst)
                              (cyc == 100) |-> 1'b0)
    vac147++;
  else $error("SVA-147 vacuous assertion failed");
  a_sva147_n: assert property (@(posedge clk) disable iff (rst)
                              (cyc == 4) |-> 1'b1)
    nonvac147++;
  else $error("SVA-147 nonvacuous assertion failed");
  a_sva147_f: assert property (@(posedge clk) disable iff (rst)
                              (cyc == 5) |-> 1'b0)
  else fail147++;

  // SVA-148: disable iff observes current reset while the clocked RTL uses NBA.
  a_sva148: assert property (@(posedge clk) disable iff (rst)
                            (cyc == 2) |-> ##1 1'b1)
    hit148++;
  else $error("SVA-148 disable/current-value failed");

  property prop_sva149;
    disable iff (1'b0) 1'b1;
  endproperty
  // SVA-149: Declaration disable overrides the module default for this instance.
  a_sva149: assert property (@(posedge clk) prop_sva149) hit149++;
  else $error("SVA-149 disable precedence failed");

  // SVA-152: A property reads a sampled clocking-block input.
  a_sva152: assert property (@(posedge clk) disable iff (rst) cb.a == $sampled(a))
    hit152++;
  else $error("SVA-152 clocking-block sample failed");

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 1) rst <= 0;
    a <= (cyc == 2);
    b <= (cyc == 4);
  end

  initial begin
    wait (cyc >= 3);
    #1 abort_async = 1;
    #1 abort_async = 0;
    abort_sync = 1;
    @(posedge clk);
    abort_sync = 0;
  end

  initial begin
    wait (cyc == 12);
    #1;
    `checkd(fail147, 1);
    if (hit124 == 0 || hit125 == 0 || hit136 == 0 || hit142 == 0) `stop;
    if (u_procedural.hit143 == 0 || hit146 == 0) `stop;
    `checkd(u_procedural.pass144, 1);
    `checkd(u_procedural.fail144, 1);
    `checkd(u_procedural.pass144_delay, 1);
    `checkd(u_procedural.fail144_delay, 1);
    `checkd(u_procedural.unused144, 0);
    if (vac147 == 0 || nonvac147 == 0 || hit148 == 0 || hit149 == 0 || hit152 == 0) `stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
