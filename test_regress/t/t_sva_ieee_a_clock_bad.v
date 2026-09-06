// DESCRIPTION: Verilator: IEEE 1800 SVA missing assertion clock diagnostic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit a;

  // SVA-018: A concurrent assertion with no explicit, inferred, or default
  // clock is illegal.  Passing this regression means a user diagnostic was
  // produced instead of an internal error.
  a_sva_018: assert property (a)
    $error("SVA-018 unclocked assertion unexpectedly ran");
  else $error("SVA-018 unclocked assertion unexpectedly ran");
endmodule
