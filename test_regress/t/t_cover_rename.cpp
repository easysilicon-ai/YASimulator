// DESCRIPTION: Verilator: Coverage hierarchy renaming scales and preserves counter aliases
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated.h"
#include "verilated_cov.h"

#include <cstdio>
#include <vector>

template <typename T>
static void insertCounter(VerilatedCovContext* covp, T* countp, const char* commentp) {
    VL_COVER_INSERT(covp, "initial", countp, "comment", commentp, "per_instance", "1");
}

static void writeCoverage(VerilatedCovContext* covp, const char* filenamep) {
    covp->write(std::string{VL_STRINGIFY(TEST_OBJ_DIR)} + "/" + filenamep);
}

int main(int argc, char** argv) {
    VerilatedContext context;
    context.commandArgs(argc, argv);
    VerilatedCovContext* const covp = context.coveragep();
    uint32_t shared = 0;
    uint32_t late = 0;
    uint64_t wide = 0;
    covp->renameHier(&shared, "unregistered");

    // The same counter can back several separately named coverage records.
    insertCounter(covp, &shared, "kept_shared");
    insertCounter(covp, &shared, "dropped_shared");
    insertCounter(covp, &wide, "kept_wide");
    shared = 7;
    wide = 0x100000003ULL;

    // A VIP can register hundreds of thousands of cross bins before naming them.
    // Rename all counters in reverse order to exercise lookup across the full table.
    static constexpr uint32_t POINTS = 300000;
    std::vector<uint32_t> counts(POINTS);
    for (uint32_t i = 0; i < POINTS; ++i) {
        insertCounter(covp, &counts[i], "stress");
        counts[i] = 1;
    }
    for (uint32_t i = POINTS; i > 0; --i) { covp->renameHier(&counts[i - 1], "stress.renamed"); }
    covp->renameHier(&shared, "shared.renamed");
    insertCounter(covp, &late, "kept_late");
    late = 11;
    covp->renameHier(&late, "late.renamed");
    writeCoverage(covp, "rename1.dat");

    // Filtering must invalidate removed entries without losing surviving aliases.
    covp->zero();
    shared = 5;
    late = 13;
    covp->clearNonMatch("kept_");
    covp->renameHier(&shared, "shared.kept");
    covp->renameHier(&counts[0], "removed");
    covp->clearNonMatch(nullptr);
    covp->clearNonMatch("");
    covp->renameHier(&late, "late.retained");
    writeCoverage(covp, "rename2.dat");

    insertCounter(covp, &shared, "kept_alias");
    shared = 19;
    covp->renameHier(&shared, "shared.alias");
    writeCoverage(covp, "rename3.dat");

    // Reusing an address after clear() must not reach any deleted coverage record.
    covp->clear();
    covp->renameHier(&shared, "before_reinsert");
    insertCounter(covp, &shared, "reinserted");
    shared = 23;
    covp->renameHier(&shared, "fresh");
    writeCoverage(covp, "rename4.dat");
    std::printf("*-* All Finished *-*\n");
    return 0;
}
