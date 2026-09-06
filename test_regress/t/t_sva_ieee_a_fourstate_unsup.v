// DESCRIPTION: Verilator: IEEE 1800 SVA constant four-state truth test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int sva006_passes = 0;
  int sva006_failures = 0;
  int sva020_case_passes = 0;
  int sva020_logic_failures = 0;
  int sva020_unknown_passes = 0;
  int sva020_known_passes = 0;
  int disable_unknown_failures = 0;
  int antecedent_unknown_vacuous = 0;
  int consequent_unknown_failures = 0;
  int unknown_cover_hits = 0;

  // SVA-020: Case equality of identical X patterns is true, whereas logical
  // equality has an unknown result and must not pass.  This legal property is
  // kept beside SVA-006 because both require four-state assertion evaluation.
  a_sva_020_case: assert property (@(posedge clk) (4'b10x1 === 4'b10x1))
    sva020_case_passes++;
  else $error("SVA-020 case equality failed");
  a_sva_020_logic: assert property (@(posedge clk) (4'b10x1 == 4'b10x1))
    $error("SVA-020 logical equality containing X unexpectedly passed");
  else sva020_logic_failures++;
  a_sva_020_isunknown: assert property (@(posedge clk) $isunknown(4'b10x1))
    sva020_unknown_passes++;
  else $error("SVA-020 constant X was not reported unknown");
  a_sva_020_known: assert property (@(posedge clk) !$isunknown(4'b1001))
    sva020_known_passes++;
  else $error("SVA-020 known constant was reported unknown");

  // An unknown disable condition is not true and therefore does not disable the
  // attempt.  The false property must execute its failure action.
  a_sva_020_disable: assert property (@(posedge clk) disable iff (1'bx) 1'b0)
    $error("SVA-020 false property unexpectedly passed");
  else disable_unknown_failures++;

  // A constant unknown sequence item does not match.  It therefore makes an
  // implication antecedent vacuous, fails as a consequent, and never covers.
  a_sva_020_antecedent: assert property (@(posedge clk) 1'bx |-> 1'b0)
    antecedent_unknown_vacuous++;
  else $error("SVA-020 unknown antecedent was not vacuous");
  a_sva_020_consequent: assert property (@(posedge clk) 1'b1 |-> 1'bx)
    $error("SVA-020 unknown consequent unexpectedly passed");
  else consequent_unknown_failures++;
  c_sva_020_unknown: cover property (@(posedge clk) 1'bx) unknown_cover_hits++;

  // SVA-072 is now an executable behavior check in t_sva_past_default.v.

  initial begin
    // SVA-006: only a known one succeeds.  --x-assign 1 is intentionally used
    // by the driver so these checks cannot pass by resolving X/Z to zero.
    a_sva_006_one: assert (1'b1) sva006_passes++; else $error("SVA-006 one failed");
    a_sva_006_zero: assert (1'b0) $error("SVA-006 zero passed"); else sva006_failures++;
    a_sva_006_x: assert (1'bx) $error("SVA-006 X passed"); else sva006_failures++;
    a_sva_006_z: assert (1'bz) $error("SVA-006 Z passed"); else sva006_failures++;

    #1 clk = 1;
    #1 clk = 0;
    #1;
    if (sva006_passes != 1 || sva006_failures != 3 || sva020_case_passes != 1
        || sva020_logic_failures != 1 || sva020_unknown_passes != 1
        || sva020_known_passes != 1 || disable_unknown_failures != 1
        || antecedent_unknown_vacuous != 1 || consequent_unknown_failures != 1
        || unknown_cover_hits != 0) begin
      $error("SVA four-state counts got %0d/%0d/%0d/%0d/%0d/%0d/%0d/%0d/%0d/%0d",
             sva006_passes, sva006_failures, sva020_case_passes, sva020_logic_failures,
             sva020_unknown_passes, sva020_known_passes, disable_unknown_failures,
             antecedent_unknown_vacuous, consequent_unknown_failures, unknown_cover_hits);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
