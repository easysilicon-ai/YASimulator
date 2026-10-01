// -*- mode: C++; c-file-style: "cc-mode" -*-
// DESCRIPTION: Verilator: Disabling a fork keeps child processes alive across callbacks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated_timing.h"

#include <iostream>

static VlProcessRef* s_victimp = nullptr;
static std::weak_ptr<VlProcess> s_victimWeak;
static bool s_victimDestroyedEarly = false;

static void releaseVictim(void*) {
    s_victimp->reset();
    s_victimDestroyedEarly = s_victimWeak.expired();
}

static bool checkChildrenLifetime(int mode) {
    const VlProcessRef parentp = std::make_shared<VlProcess>();
    VlProcessRef child1p = std::make_shared<VlProcess>(parentp);
    VlProcessRef child2p = std::make_shared<VlProcess>(parentp);
    // VlProcess visits children in pointer order. The first child's coroutine
    // deleter releases the only external reference to the second child.
    VlProcessRef triggerp
        = child1p.get() < child2p.get() ? std::move(child1p) : std::move(child2p);
    VlProcessRef victimp = child1p ? std::move(child1p) : std::move(child2p);
    s_victimp = &victimp;
    s_victimWeak = victimp;
    s_victimDestroyedEarly = false;
    triggerp->suspendedCoroutine(reinterpret_cast<void*>(1), releaseVictim);
    if (mode == 0) {
        parentp->disableFork();
    } else if (mode == 1) {
        parentp->state(VlProcess::KILLED);
    } else {
        triggerp->deferredAssertionReport(true);
        victimp->deferredAssertionReport(true);
        parentp->flushDeferredAssertions();
    }
    s_victimp = nullptr;
    return !s_victimDestroyedEarly && triggerp->state() == VlProcess::KILLED && !victimp;
}

static bool checkSelfLifetime() {
    VlProcessRef processp = std::make_shared<VlProcess>();
    VlProcess* const rawp = processp.get();
    s_victimp = &processp;
    s_victimWeak = processp;
    s_victimDestroyedEarly = false;
    processp->suspendedCoroutine(reinterpret_cast<void*>(1), releaseVictim);
    rawp->state(VlProcess::KILLED);
    s_victimp = nullptr;
    return !s_victimDestroyedEarly && !processp;
}

int main() {
    for (int mode = 0; mode < 3; ++mode) {
        if (!checkChildrenLifetime(mode)) return 1;
    }
    if (!checkSelfLifetime()) return 1;
    std::cout << "*-* All Finished *-*\n";
    return 0;
}
