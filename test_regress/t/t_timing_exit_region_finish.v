// DESCRIPTION: Verilator: Propagate finish through split early-exit regions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
`define field(N) \
  if (selector >= (N)) begin \
    sum += (N) + 1; \
    if (selector == (N)) finisher.finish_now(); \
    if (selector == ((N) + 128)) return; \
    sum += 100; \
  end
// verilog_format: on

module t;
  bit did_finish;
  class BaseFinisher;
    virtual function void finish_now();
    endfunction
  endclass
  class Finisher extends BaseFinisher;
    virtual function void finish_now();
      did_finish = 1;
      $finish;
    endfunction
  endclass
  class Worker;
    int sum;
    bit did_more;
    BaseFinisher finisher;
    function void work(int selector);
      `field(0);
      `field(1);
      `field(2);
      `field(3);
      `field(4);
      `field(5);
      `field(6);
      `field(7);
      `field(8);
      `field(9);
      `field(10);
      `field(11);
      `field(12);
      `field(13);
      `field(14);
      `field(15);
      `field(16);
      `field(17);
      `field(18);
      `field(19);
      `field(20);
      `field(21);
      `field(22);
      `field(23);
      `field(24);
      `field(25);
      `field(26);
      `field(27);
      `field(28);
      `field(29);
      `field(30);
      `field(31);
      `field(32);
      `field(33);
      `field(34);
      `field(35);
      `field(36);
      `field(37);
      `field(38);
      `field(39);
      `field(40);
      `field(41);
      `field(42);
      `field(43);
      `field(44);
      `field(45);
      `field(46);
      `field(47);
      `field(48);
      `field(49);
      `field(50);
      `field(51);
      `field(52);
      `field(53);
      `field(54);
      `field(55);
      `field(56);
      `field(57);
      `field(58);
      `field(59);
      `field(60);
      `field(61);
      `field(62);
      `field(63);
      did_more = 1;
    endfunction
  endclass
  Worker worker;
  initial begin
    Finisher finisher;
    worker = new;
    finisher = new;
    worker.finisher = finisher;
    fork
      begin
        worker.work(17);
        worker.did_more = 1;
      end
      begin
        #1;
        worker.did_more = 1;
      end
    join
    `stop;
  end
  final begin
    `checkd(did_finish, 1'b1);
    `checkd(worker.did_more, 1'b0);
    `checkd(worker.sum, 1871);
    $write("*-* All Finished *-*\n");
  end
endmodule
