// DESCRIPTION: Verilator: Dynamic four-state bit-vector system functions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [3:0] value;
  logic control;
  int impure_calls = 0;
  bit impure_hot;
  bit impure_hot0;
  int impure_ones;
  int impure_index_calls = 0;
  int impure_control_calls = 0;
  int impure_truth_calls = 0;
  int truth_failures = 0;
  logic [1:0] truth_value;
  logic [3:0] values [0:2];

  function automatic bit impure_one();
    impure_calls++;
    return 1'b1;
  endfunction

  function automatic int impure_index();
    impure_index_calls++;
    return 1;
  endfunction

  function automatic logic impure_control();
    impure_control_calls++;
    return 1'bx;
  endfunction

  function automatic logic [1:0] impure_truth();
    impure_truth_calls++;
    return truth_value;
  endfunction

  initial begin
    value = 4'b10xz;
    #1;
    assert ($countones(value) == 1);
    assert ($onehot(value) == 1);
    assert ($onehot0(value) == 1);
    assert ($countbits(value, '1) == 1);
    assert ($countbits(value, '0) == 1);
    assert ($countbits(value, 'x) == 1);
    assert ($countbits(value, 'z) == 1);
    assert ($countbits(value, 'x, 'z) == 2);

    control = 1'bx;
    assert ($countbits(value, control) == 1);
    control = 1'bz;
    assert ($countbits(value, control) == 1);

    value = 4'bx011;
    assert ($countones(value) == 2);
    assert ($onehot(value) == 0);
    assert ($onehot0(value) == 0);

    value = 4'bxz00;
    assert ($countones(value) == 0);
    assert ($onehot(value) == 0);
    assert ($onehot0(value) == 1);

    // The ordinary value expression is evaluated once. Its independently derived X/Z mask is
    // pure because the side-effecting call returns a two-state bit, so mask propagation must not
    // duplicate that call.
    value = 4'b00xz;
    impure_hot = $onehot({impure_one(), value[2:0]});
    impure_hot0 = $onehot0({impure_one(), value[2:0]});
    impure_ones = $countones({impure_one(), value[2:0]});
    assert (impure_hot == 1);
    assert (impure_hot0 == 1);
    assert (impure_ones == 1);
    assert (impure_calls == 3);

    // A dynamic index contributes to both the ordinary selected value and its X/Z mask.  The
    // index expression must be evaluated once and shared by both paths.
    value = 4'b10xz;
    assert ($onehot(value[impure_index() +: 3]) == 1);
    assert ($onehot0(value[impure_index() +: 3]) == 1);
    assert ($countones(value[impure_index() +: 3]) == 1);
    assert (impure_index_calls == 3);

    values[0] = 4'b0000;
    values[1] = 4'b1x0z;
    values[2] = 4'b1111;
    assert ($countones(values[impure_index()]) == 1);
    assert (impure_index_calls == 4);

    // Controls are evaluated once as well, including a four-state function result.
    assert ($countbits(value, impure_control()) == 1);
    assert (impure_control_calls == 1);

    // Assertion truth conversion follows four-state boolean semantics: a known one makes a
    // vector true, while zero plus unknown remains unknown and therefore fails the assertion.
    truth_value = 2'b1x;
    assert (truth_value) else truth_failures++;
    truth_value = 2'b0x;
    assert (truth_value) else truth_failures++;
    truth_value = 2'b00;
    assert (truth_value) else truth_failures++;
    assert (truth_failures == 2);

    // The value and X/Z mask needed by assertion truth conversion share one evaluation.
    truth_value = 2'b1x;
    assert (impure_truth()) else truth_failures++;
    assert (impure_truth_calls == 1);
    assert (truth_failures == 2);

    // Expression lifting must retain conditional and short-circuit evaluation.  Neither
    // unselected call below may execute.
    control = 1'b0;
    impure_hot = control ? $onehot(value[impure_index() +: 3]) : 1'b1;
    assert (impure_hot == 1);
    assert (!(control && $onehot(value[impure_index() +: 3])));
    assert (impure_index_calls == 4);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
