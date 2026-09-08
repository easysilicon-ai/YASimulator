// -*- mode: C++; c-file-style: "cc-mode" -*-
// DESCRIPTION: Verilator: Exact assertion attempt registry lifecycle
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated.h"

// These require the above. Comment prevents clang-format moving them
#include "TestCheck.h"

int errors = 0;
double sc_time_stamp() { return 0; }

static void checkReplacement() {
    VerilatedContext context;
    VlAssertionState first, second;
    context.assertionStateRegister(&first, 1, 1);
    context.assertionStateRegister(&second, 1, 1);
    const VlProcessRef processp = std::make_shared<VlProcess>();
    context.time(7);
    const VlAssertionAttempt a = first.assertAttempt();
    context.assertProcessRegister(1, 1, &first, &a, processp);
    context.assertProcessRegister(1, 1, &first, &a, processp);
    TEST_CHECK_Z(context.assertionStepCtl(&first, 7, true));
    context.assertProcessUnregister(processp.get());
    TEST_CHECK_NZ(context.assertionStepCtl(&first, 7, true));
    context.assertProcessUnregister(processp.get());  // Absent is a no-op

    for (int replacement = 0; replacement < 4; ++replacement) {
        context.time(10 + replacement);
        const VlAssertionAttempt old = first.assertAttempt();
        context.assertProcessRegister(1, 1, &first, &old, processp);
        context.time(20 + replacement);
        const VlAssertionAttempt next = second.assertAttempt();
        // Replace the same process with another state, timestamp, non-exact
        // registration, or no state. No old index count may survive replacement.
        context.assertProcessRegister(1, 1, replacement == 3 ? nullptr : &second,
                                      replacement >= 2 ? nullptr : &next, processp);
        const VlProcessRef peerp = std::make_shared<VlProcess>();
        context.assertProcessRegister(1, 1, &first, &old, peerp);
        context.assertProcessUnregister(peerp.get());
        TEST_CHECK_NZ(context.assertionStepCtl(&first, old.startTime(), true));
        context.assertProcessUnregister(processp.get());
        if (replacement < 2) {
            TEST_CHECK_NZ(context.assertionStepCtl(&second, next.startTime(), true));
        }
    }
}

static void checkSharedAndIndependentAttempts() {
    VerilatedContext context;
    VlAssertionState first, second;
    context.assertionStateRegister(&first, 1, 1);
    context.assertionStateRegister(&second, 1, 1);
    std::vector<VlProcessRef> processes;
    // Include 16000 distinct attempts in the production path, without a flaky
    // wall-clock assertion. Debug builds recompute the full map as an oracle.
#ifdef VL_DEBUG
    constexpr int count = 64;
#else
    constexpr int count = 16000;
#endif
    for (int i = 0; i < count; ++i) {
        context.time(i);
        const VlAssertionAttempt a = first.assertAttempt();
        const VlAssertionAttempt b = second.assertAttempt();
        const VlProcessRef rootp = std::make_shared<VlProcess>();
        const VlProcessRef childp = std::make_shared<VlProcess>(rootp);
        const VlProcessRef otherp = std::make_shared<VlProcess>();
        context.assertProcessRegister(1, 1, &first, &a, rootp);
        context.assertProcessRegister(1, 1, &first, &a, childp);
        context.assertProcessRegister(1, 1, &second, &b, otherp);
        processes.insert(processes.end(), {rootp, childp, otherp});
    }
    for (int i = count - 1; i >= 0; --i) {
        context.assertProcessUnregister(processes[3 * i].get());
        TEST_CHECK_Z(context.assertionStepCtl(&first, i, true));
        TEST_CHECK_Z(context.assertionStepCtl(&second, i, true));
        context.assertProcessUnregister(processes[3 * i + 1].get());
        TEST_CHECK_NZ(context.assertionStepCtl(&first, i, true));
        TEST_CHECK_Z(context.assertionStepCtl(&second, i, true));
        context.assertProcessUnregister(processes[3 * i + 2].get());
        TEST_CHECK_NZ(context.assertionStepCtl(&second, i, true));
    }
}

static void checkExpiredAndReset() {
    for (int path = 0; path < 5; ++path) {
        VerilatedContext context;
        VlAssertionState state;
        context.assertionStateRegister(&state, 1, 1);
        context.time(7);
        const VlAssertionAttempt a = state.assertAttempt();
        const VlProcessRef livep = std::make_shared<VlProcess>();
        context.assertProcessRegister(1, 1, &state, &a, livep);
        {
            const VlProcessRef expiredp = std::make_shared<VlProcess>();
            context.assertProcessRegister(1, 1, &state, &a, expiredp);
        }
        switch (path) {
        case 0: context.assertCtl(5, 1, 1); break;
        case 1: context.assertProcessKill(&state); break;
        case 2: context.assertProcessKill(&state, 7); break;
        case 3: context.assertionStateCtl(&state, 5, 1, 1, 1, 1); break;
        case 4: context.assertionStateReset(&state); break;
        }
        context.assertProcessUnregister(livep.get());
        TEST_CHECK_NZ(context.assertionStepCtl(&state, 7, true));
        // Reuse the state after killing/resetting, then explicitly unregister it
        // while a process is still registered, as on model teardown.
        context.time(8);
        const VlAssertionAttempt b = state.assertAttempt();
        context.assertProcessRegister(1, 1, &state, &b, livep);
        context.assertionStateUnregister(&state);
        context.assertProcessUnregister(livep.get());
        TEST_CHECK_NZ(context.assertionStepCtl(&state, 8, true));
    }
}

int main() {
    checkReplacement();
    checkSharedAndIndependentAttempts();
    checkExpiredAndReset();
    if (errors) return 1;
    std::cout << "*-* All Finished *-*\n";
    return 0;
}
