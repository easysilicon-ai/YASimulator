// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: Four-state event-network performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#ifndef VM_PREFIX
#define VM_PREFIX Vt_sva_fourstate_perf_event
#define VM_PREFIX_INCLUDE "Vt_sva_fourstate_perf_event.h"
#endif
#include VM_PREFIX_INCLUDE

#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

static void mix(uint32_t& checksum, uint32_t value) {
    checksum = (checksum << 5) | (checksum >> 27);
    checksum ^= value + 0x9e3779b9U;
}

#ifndef VL_FOURSTATE_PERF_ONLY
static bool isPosedge(uint8_t oldState, uint8_t newState) {
    return (oldState == 0 && newState != 0) || ((oldState == 2 || oldState == 3) && newState == 1);
}

static bool isNegedge(uint8_t oldState, uint8_t newState) {
    return (oldState == 1 && newState != 1) || ((oldState == 2 || oldState == 3) && newState == 0);
}

static uint8_t stateAt(uint64_t aval, uint64_t bval, int bit) {
    const uint8_t a = (aval >> bit) & 1U;
    const uint8_t b = (bval >> bit) & 1U;
    return b ? (a ? 3 : 2) : a;
}
#endif

static void evalClock(VM_PREFIX& top) {
    top.clk = 0;
    top.eval();
    top.clk = 1;
    top.eval();
}

int main(int argc, char** argv) {
    VerilatedContext context;
    context.commandArgs(argc, argv);
    uint64_t cycles = 1000;
    for (int arg = 1; arg < argc; ++arg) {
        if (std::strncmp(argv[arg], "+cycles=", 8) == 0) {
            cycles = std::strtoull(argv[arg] + 8, nullptr, 10);
        }
    }

    struct Stimulus final {
        uint64_t aval = 0;
#ifdef VL_FOURSTATE_BENCH
        uint64_t bval = 0;
#endif
    };
    constexpr size_t kStimulusCount = 4096;
    std::vector<Stimulus> stimuli(kStimulusCount);
    uint32_t random = 0x5a17c9e3U;
    for (Stimulus& stimulus : stimuli) {
        for (int bit = 0; bit < 64; ++bit) {
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
#ifdef VL_FOURSTATE_XZ_BENCH
            const uint8_t state = random & 3U;
            stimulus.aval |= static_cast<uint64_t>(state & 1U) << bit;
            stimulus.bval |= static_cast<uint64_t>((state >> 1) & 1U) << bit;
#else
            stimulus.aval |= static_cast<uint64_t>(random & 1U) << bit;
#endif
        }
    }

    VM_PREFIX top{&context};
    top.clk = 0;
    top.arst_n = 1;
    top.event_i = 0;
#ifdef VL_FOURSTATE_BENCH
    top.event_i__Vxz = 0;
#endif
    top.eval();
    top.arst_n = 0;
    top.eval();
    top.arst_n = 1;
    top.eval();

#ifndef VL_FOURSTATE_PERF_ONLY
    uint64_t referencePos = 0;
    uint64_t referenceNeg = 0;
    uint64_t referenceChange = 0;
    uint64_t previousA = 0;
    uint64_t previousB = 0;
    uint16_t referenceDivider = 0;
    std::array<uint32_t, 8> referenceDerived{};
#ifdef VL_FOURSTATE_XZ_BENCH
    std::array<bool, 16> transitionSeen{};
#endif
#endif
    uint32_t checksum = 0;

    for (uint64_t cycle = 0; cycle < cycles; ++cycle) {
        if (cycle && cycle % 257U == 0) {
            top.arst_n = 0;
            top.eval();
            top.clk = 0;
            top.eval();
            top.arst_n = 1;
            top.eval();
#ifndef VL_FOURSTATE_PERF_ONLY
            referencePos = 0;
            referenceNeg = 0;
            referenceChange = 0;
            referenceDivider = 0;
            referenceDerived.fill(0);
#endif
        }

        const Stimulus& stimulus = stimuli[cycle % stimuli.size()];
        top.event_i = stimulus.aval;
#ifdef VL_FOURSTATE_BENCH
        top.event_i__Vxz = stimulus.bval;
#endif
        top.eval();

#ifndef VL_FOURSTATE_PERF_ONLY
#ifdef VL_FOURSTATE_BENCH
        const uint64_t currentB = stimulus.bval;
#else
        const uint64_t currentB = 0;
#endif
        for (int bit = 0; bit < 64; ++bit) {
            const uint8_t oldState = stateAt(previousA, previousB, bit);
            const uint8_t newState = stateAt(stimulus.aval, currentB, bit);
            const uint64_t mask = uint64_t{1} << bit;
            if (isPosedge(oldState, newState)) referencePos ^= mask;
            if (isNegedge(oldState, newState)) referenceNeg ^= mask;
            if (oldState != newState) referenceChange ^= mask;
#ifdef VL_FOURSTATE_XZ_BENCH
            transitionSeen[oldState * 4U + newState] = true;
#endif
        }
        previousA = stimulus.aval;
        previousB = currentB;
        if (top.pos_parity_o != referencePos || top.neg_parity_o != referenceNeg
            || top.change_parity_o != referenceChange) {
            VL_PRINTF("cycle=%" PRIu64
                      " pos=%016" PRIx64 "/%016" PRIx64 " neg=%016" PRIx64 "/%016" PRIx64
                      " change=%016" PRIx64 "/%016" PRIx64 "\n",
                      cycle, static_cast<uint64_t>(top.pos_parity_o), referencePos,
                      static_cast<uint64_t>(top.neg_parity_o), referenceNeg,
                      static_cast<uint64_t>(top.change_parity_o), referenceChange);
            VL_FATAL_MT(__FILE__, __LINE__, "",
                        "four-state event result disagrees with reference");
        }
#ifdef VL_FOURSTATE_BENCH
        if (top.pos_parity_o__Vxz || top.neg_parity_o__Vxz || top.change_parity_o__Vxz) {
            VL_FATAL_MT(__FILE__, __LINE__, "", "event parity unexpectedly became unknown");
        }
#endif
#endif

#ifndef VL_FOURSTATE_PERF_ONLY
        const uint16_t oldDivider = referenceDivider;
#endif
        evalClock(top);
#ifndef VL_FOURSTATE_PERF_ONLY
        referenceDivider = oldDivider + 1U;
        for (int bit = 0; bit < 8; ++bit) {
            if (!(oldDivider & (1U << bit)) && (referenceDivider & (1U << bit))) {
                referenceDerived[bit] += bit + 1U;
            }
            if (top.derived_state_o[bit] != referenceDerived[bit]) {
                VL_FATAL_MT(__FILE__, __LINE__, "",
                            "derived-clock result disagrees with reference");
            }
#ifdef VL_FOURSTATE_BENCH
            if (top.derived_state_o__Vxz[bit]) {
                VL_FATAL_MT(__FILE__, __LINE__, "",
                            "derived-clock state unexpectedly became unknown");
            }
#endif
        }
#endif

        mix(checksum, static_cast<uint32_t>(top.pos_parity_o));
        mix(checksum, static_cast<uint32_t>(top.pos_parity_o >> 32));
        mix(checksum, static_cast<uint32_t>(top.neg_parity_o));
        mix(checksum, static_cast<uint32_t>(top.neg_parity_o >> 32));
        mix(checksum, static_cast<uint32_t>(top.change_parity_o));
        mix(checksum, static_cast<uint32_t>(top.change_parity_o >> 32));
        for (int word = 0; word < 8; ++word) mix(checksum, top.derived_state_o[word]);
    }

#ifdef VL_FOURSTATE_XZ_BENCH
#ifndef VL_FOURSTATE_PERF_ONLY
    for (bool seen : transitionSeen) {
        if (!seen) VL_FATAL_MT(__FILE__, __LINE__, "", "event workload missed a transition pair");
    }
#endif
#endif
    if (cycles == 1000) {
#ifdef VL_FOURSTATE_XZ_BENCH
        if (checksum != 0x51017b25U) {
#else
        if (checksum != 0xd9f8b506U) {
#endif
            VL_FATAL_MT(__FILE__, __LINE__, "", "event workload checksum mismatch");
        }
    }
    top.final();
    VL_PRINTF("cycles=%" PRIu64 " checksum=%08x\n", cycles, checksum);
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
