// DESCRIPTION: Verilator: Serial/parallel mode changes preserve NBA dependencies
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated.h"

#include "TestCheck.h"

#include <array>
#include <atomic>
#include <cstring>
#include <thread>
#include VM_PREFIX_INCLUDE

int errors = 0;
static const std::thread::id s_evalThread = std::this_thread::get_id();
static std::atomic<unsigned> s_mainSamples{0};
static std::atomic<unsigned> s_workerSamples{0};

extern "C" void record_thread() {
    if (std::this_thread::get_id() == s_evalThread) {
        s_mainSamples.fetch_add(1, std::memory_order_relaxed);
    } else {
        s_workerSamples.fetch_add(1, std::memory_order_relaxed);
    }
}

int main(int argc, char** argv) {
    VerilatedContext parallelContext;
    VerilatedContext mixedContext;
    TEST_CHECK_EQ(parallelContext.mtaskSerial(), false);
    TEST_CHECK_EQ(mixedContext.mtaskSerial(), false);
    parallelContext.commandArgs(argc, argv);
    mixedContext.commandArgs(argc, argv);
    bool fromArgument = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "+verilator+mtasks+serial") == 0) fromArgument = true;
    }
    TEST_CHECK_EQ(mixedContext.mtaskSerial(), fromArgument);
    parallelContext.mtaskSerial(false);
    parallelContext.threads(2);
    mixedContext.threads(2);
    VM_PREFIX parallel{&parallelContext, "parallel"};
    VM_PREFIX mixed{&mixedContext, "mixed"};
    std::array<uint32_t, 8> first{}, second{}, third{};
    uint32_t expected = 0;
    uint32_t stimulus = 1;
    unsigned parallelWorkerSamples = 0;
    for (unsigned cycle = 0; cycle < 1024; ++cycle) {
        stimulus = stimulus * 1103515245U + 12345U;
        const bool reset = cycle < 2;
        for (unsigned phase = 0; phase < 2; ++phase) {
            // Exercise both dependency-counter parities and irregular serial
            // stretches. A second context must remain in parallel mode.
            const bool serial = ((cycle * 5 + phase) % 7) < 3;
            mixedContext.mtaskSerial(serial);
            TEST_CHECK_EQ(mixedContext.mtaskSerial(), serial);
            TEST_CHECK_EQ(parallelContext.mtaskSerial(), false);
            parallel.clk = mixed.clk = phase;
            parallel.reset = mixed.reset = reset;
            parallel.stimulus = mixed.stimulus = stimulus;
            parallel.eval();
            s_mainSamples.store(0, std::memory_order_relaxed);
            s_workerSamples.store(0, std::memory_order_relaxed);
            mixed.eval();
            if (phase) {
                const unsigned workers = s_workerSamples.load(std::memory_order_relaxed);
                TEST_CHECK_EQ(s_mainSamples.load(std::memory_order_relaxed) + workers, 24);
                if (serial) {
                    TEST_CHECK_EQ(workers, 0);
                } else {
                    parallelWorkerSamples += workers;
                }
                std::array<uint32_t, 8> nextFirst{}, nextSecond{}, nextThird{};
                for (unsigned lane = 0; lane < 8; ++lane) {
                    if (!reset) {
                        nextFirst[lane] = first[lane] * 1664525U
                                          + (stimulus ^ (0x9e3779b9U * lane)) + 1013904223U;
                        nextSecond[lane] = second[lane] * 1664525U + first[lane]
                                           + first[(lane + 1) % 8] + 1013904223U;
                        nextThird[lane] = third[lane] * 1664525U
                                          + (second[lane] ^ second[(lane + 3) % 8]) + 1013904223U;
                    }
                }
                first = nextFirst;
                second = nextSecond;
                third = nextThird;
                expected = 0;
                for (unsigned lane = 0; lane < 8; ++lane) expected += third[lane] * (lane + 1U);
            }
            TEST_CHECK_EQ(parallel.checksum, expected);
            TEST_CHECK_EQ(mixed.checksum, expected);
            if (errors) return 1;
            parallelContext.timeInc(1);
            mixedContext.timeInc(1);
        }
    }
    TEST_CHECK_EQ(parallelWorkerSamples > 0, true);
    parallel.final();
    mixed.final();
    if (!errors) VL_PRINTF("*-* All Finished *-*\n");
    return errors ? 1 : 0;
}
