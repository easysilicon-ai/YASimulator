// DESCRIPTION: Verilator: IEEE 1800 SVA recursive property diagnostics
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t(input clk);
  // SVA-130: Unguarded recursion is illegal and must terminate diagnostically.
  property p130;
    p130;
  endproperty
  assert property (@(posedge clk) p130);

  // A recursive property declaration cannot contain disable iff.
  property p130_disable(local input int depth);
    disable iff (1'b0) (depth == 0) or (1'b1 |=> p130_disable(depth - 1));
  endproperty
  assert property (@(posedge clk) p130_disable(1));

  // Property not cannot be applied to an expression that instantiates a recursive property.
  property p130_not(local input int depth);
    (depth == 0) or (1'b1 |=> p130_not(depth - 1));
  endproperty
  assert property (@(posedge clk) not p130_not(1));

  // Likewise, explicit strong cannot wrap such an expression.
  property p130_strong(local input int depth);
    (depth == 0) or (1'b1 |=> p130_strong(depth - 1));
  endproperty
  assert property (@(posedge clk) strong(p130_strong(1)));

  // A valid time-advancing recursive expansion is bounded to protect
  // compilation from adversarial constant recursion depths.
  property p130_limit(local input int depth);
    (depth == 0) or (1'b1 |=> p130_limit(depth - 1));
  endproperty
  assert property (@(posedge clk) p130_limit(1025));
endmodule
