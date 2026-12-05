// DESCRIPTION: Verilator: Runtime trigger registry ordering and coroutine boundary checks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated.h"
#include "verilated_trigger_registry.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

static void check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "REGISTRY_BOUNDARY_FAILED %s\n", message);
        std::exit(1);
    }
}

static VlCoroutine once(VlTriggerScheduler& scheduler, std::vector<unsigned>& trace,
                        unsigned token, bool ready) {
    co_await scheduler.trigger(ready, nullptr);
    trace.push_back(token);
}

static VlCoroutine crossing(VlTriggerScheduler& first, VlTriggerScheduler& second,
                            std::vector<unsigned>& trace, unsigned token) {
    co_await first.trigger(false, nullptr);
    trace.push_back(token);
    co_await second.trigger(true, nullptr);
    trace.push_back(token + 1);
}

static VlCoroutine stop(VlTriggerScheduler& scheduler, VerilatedContext& context,
                        std::vector<unsigned>& trace, unsigned token) {
    co_await scheduler.trigger(false, nullptr);
    trace.push_back(token);
    context.gotFinish(true);
}

static std::vector<unsigned> run(bool sparse) {
    VerilatedContext context;
    context.threads(1);
    VlTriggerSchedulerRegistry registry;
    std::array<VlTriggerScheduler, 193> schedulers;
    std::array<CData, 193> empty{};
    for (unsigned id = 0; id < schedulers.size(); ++id) { schedulers[id].trackEmpty(empty[id]); }
    registry.initialize(193, 5);
    for (unsigned id = 0; id < schedulers.size(); ++id) {
        registry.addScheduler(schedulers[id], id == 1 || id == 64 || id == 128 || id == 192);
        registry.addTrigger(id, id / 64, QData{1} << (id % 64));
        // Duplicate/multiword edges must still ready and resume once in ordinal order.
        registry.addTrigger(id, id / 64, QData{1} << (id % 64));
    }
    registry.addTrigger(129, 4, 1);
    std::vector<unsigned> trace;
    const auto cycle = [&](const std::vector<unsigned>& ids, const std::vector<unsigned>& merged,
                           unsigned finishAt) {
        if (sparse) {
            std::array<QData, 5> readyWords{};
            std::array<QData, 5> moveWords{};
            for (unsigned id : ids) {
                if (id == 129)
                    readyWords[4] |= 1;
                else
                    readyWords[id / 64] |= QData{1} << (id % 64);
            }
            registry.ready(readyWords);
            for (unsigned id : merged) {
#ifdef YVS_REGISTRY_NEGATIVE_NO_MERGE
                if (id == 65 && ids.empty()) continue;
#endif
                if (id == 129)
                    moveWords[4] |= 1;
                else
                    moveWords[id / 64] |= QData{1} << (id % 64);
            }
            registry.moveToResumeQueue(moveWords);
            for (unsigned end : {63U, 64U, 65U, 128U, 129U, 192U, 193U}) {
                registry.resume(end);
                if (end == finishAt) context.gotFinish(true);
            }
        } else {
            for (unsigned id = 0; id < schedulers.size(); ++id) {
                if (std::find(ids.begin(), ids.end(), id) != ids.end()) schedulers[id].ready();
            }
            for (VlTriggerScheduler& scheduler : schedulers) scheduler.moveToResumeQueue();
            for (unsigned id = 0; id < schedulers.size(); ++id) {
                schedulers[id].resume();
                if (id + 1 == finishAt) context.gotFinish(true);
            }
        }
    };

    // Independent full-word and partial-final-word identities, in native ordinal order.
    std::vector<VlCoroutine> waiters;
    const std::vector<unsigned> edges{192, 191, 129, 128, 127, 126, 65, 64, 63, 62, 1, 0};
    for (unsigned id : edges) waiters.emplace_back(once(schedulers[id], trace, id, false));
    cycle(edges, edges, 0);
    check(trace == std::vector<unsigned>({0, 1, 62, 63, 64, 65, 126, 127, 128, 129, 191, 192}),
          "word-boundary order or final partial word");

    // Cross both a forward word boundary and an already-passed ordinal.
    VlCoroutine forward = crossing(schedulers[63], schedulers[64], trace, 1000);
    VlCoroutine backward = crossing(schedulers[128], schedulers[1], trace, 2000);
    cycle({128, 63}, {128, 63}, 0);
    check(trace.size() == 14 && trace[12] == 1000 && trace[13] == 2000,
          "late ready=true coroutine resumed in the same move stage");
    cycle({}, {}, 0);
    check(trace.size() == 16 && trace[14] == 2001 && trace[15] == 1001,
          "late ready=true coroutine did not resume in next native ordinal order");

    // A before-trigger hook arms a nonfallback queue after global ready selection.
    VlCoroutine postMerge = once(schedulers[65], trace, 3000, false);
    schedulers[65].ready();
    cycle({}, {65}, 0);
    check(trace.back() == 3000 && empty[65], "post-merge external ready was lost");

    // Finishing inside a resumed coroutine must clear all later ordinals, including
    // unselected awaiting queues, while an earlier awaiting queue remains reusable.
    VlCoroutine lower = once(schedulers[0], trace, 4000, false);
    VlCoroutine stopper = stop(schedulers[64], context, trace, 5000);
    VlCoroutine higher = once(schedulers[129], trace, 6000, false);
    cycle({129, 64}, {129, 64}, 0);
    check(trace.back() == 5000 && !empty[0] && empty[129], "finish inside resume");
    context.gotFinish(false);
    cycle({0}, {0}, 0);
    check(trace.back() == 4000 && empty[0], "earlier ordinal after finish");

    // Finish at a segment boundary and before moving, then reuse a different context.
    VlCoroutine boundary = once(schedulers[128], trace, 7000, false);
    cycle({}, {}, 128);
    check(empty[128] && trace.back() == 4000, "finish between resume segments");
    context.gotFinish(false);
    VlCoroutine beforeMove = once(schedulers[192], trace, 8000, false);
    context.gotFinish(true);
    cycle({}, {}, 0);
    check(empty[192] && trace.back() == 4000, "finish before move");
    context.gotFinish(false);
    VlCoroutine fresh = once(schedulers[192], trace, 9000, false);
    cycle({192}, {192}, 0);
    check(trace.back() == 9000 && empty[192], "final-word reuse after finish");
    // Independently exercise every one-hot input, not only word-boundary identities.
    std::vector<VlCoroutine> allBits;
    for (unsigned id = 0; id < schedulers.size(); ++id) {
        allBits.emplace_back(once(schedulers[id], trace, 10000 + id, false));
    }
    const size_t beforeAll = trace.size();
    for (unsigned id = 0; id < schedulers.size(); ++id) {
        cycle({id}, {id}, 0);
        check(trace.size() == beforeAll + id + 1 && trace.back() == 10000 + id,
              "one-hot trigger edge membership");
    }
    return trace;
}

void t_timing_trigger_registry_check() {
    VerilatedContext* const previousp = Verilated::threadContextp();
    const std::vector<unsigned> original = run(false);
    const std::vector<unsigned> indexed = run(true);
    check(original == indexed, "full native and indexed coroutine traces differ");
    check(run(false) == original && run(true) == indexed, "independent context reuse differs");
    Verilated::threadContextp(previousp);
    std::printf("REGISTRY_BOUNDARY_PASS tokens=%zu contexts=4 bits=63,64,65,127,128,129,191,192 "
                "late_forward=1 late_backward=1 post_merge=1 finish_paths=3 "
                "one_hot=193 multiword=1\n",
                indexed.size());
}

#ifdef VL_TEST_RUNTIME_STANDALONE
int main() { t_timing_trigger_registry_check(); }
#endif
