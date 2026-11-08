// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Indexed dispatch of statically allocated trigger schedulers
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#ifndef VERILATOR_VERILATED_TRIGGER_REGISTRY_H_
#define VERILATOR_VERILATED_TRIGGER_REGISTRY_H_

#include "verilated_timing.h"

#include <algorithm>
#include <cassert>
#include <vector>

/// Model-owned dispatch metadata for static trigger schedulers.
/// Calls run on the same scheduling thread as VlTriggerScheduler. Registration is completed
/// during model initialization, before dispatch begins. Scheduler ordinals retain source order.
class VlTriggerSchedulerRegistry final {
    struct Scheduler final {
        VlTriggerScheduler* schedulerp;
        const char* descriptionp;
    };
    struct Edge final {
        QData mask;
        uint32_t scheduler;
    };

    std::vector<Scheduler> m_schedulers;
    std::vector<std::vector<Edge>> m_wordEdges;
    std::vector<uint32_t> m_fallback;
    std::vector<CData> m_empty;  // Fixed-size storage; registered references never move
    std::vector<QData> m_ready;
    std::vector<QData> m_move;
    std::vector<uint32_t> m_pending;
    uint32_t m_cursor = 0;
    uint32_t m_resumePosition = 0;

    static void select(std::vector<QData>& bits, uint32_t id) {
        bits[id / VL_QUADSIZE] |= QData{1} << (id % VL_QUADSIZE);
    }

    template <typename T_Callback>
    void eachSet(const std::vector<QData>& bits, const T_Callback& callback) {
        for (uint32_t word = 0; word < bits.size(); ++word) {
            QData value = bits[word];
            while (value) {
                const QData lowest = value & (~value + QData{1});
                const uint32_t bit = VL_MOSTSETBITP1_Q(lowest) - 1;
                const uint32_t id = word * VL_QUADSIZE + bit;
                assert(id < m_schedulers.size());
                callback(id);
                value &= value - 1;
            }
        }
    }

    template <typename T_Triggers>
    void selectTriggers(const T_Triggers& triggers, std::vector<QData>& selected) {
        assert(m_schedulers.size() == m_empty.size());
        assert(m_wordEdges.size() <= triggers.size());
        std::fill(selected.begin(), selected.end(), 0);
        for (uint32_t word = 0; word < m_wordEdges.size(); ++word) {
            const QData value = triggers[word];
            if (!value) continue;
            for (const Edge& edge : m_wordEdges[word]) {
                if (value & edge.mask) select(selected, edge.scheduler);
            }
        }
    }

    VL_UNCOPYABLE(VlTriggerSchedulerRegistry);

public:
    VlTriggerSchedulerRegistry() = default;

    /// Allocate all flag storage before any scheduler retains a flag reference.
    void initialize(uint32_t schedulers, uint32_t triggerWords) {
        assert(schedulers && m_empty.empty());
        m_schedulers.reserve(schedulers);
        m_empty.assign(schedulers, 1);
        m_wordEdges.resize(triggerWords);
        m_ready.resize((schedulers + VL_QUADSIZE - 1) / VL_QUADSIZE);
        m_move.resize(m_ready.size());
        m_pending.reserve(schedulers);
    }

    /// Register the next scheduler in its original ready/move/resume ordinal order.
    /// Fallback covers direct ready requests or other uses not represented by trigger masks.
    void addScheduler(VlTriggerScheduler& scheduler, bool fallback,
                      const char* descriptionp = VL_UNKNOWN) {
        const uint32_t id = static_cast<uint32_t>(m_schedulers.size());
        assert(id < m_empty.size());
        m_schedulers.push_back({&scheduler, descriptionp});
        if (fallback) {
            m_fallback.push_back(id);
            scheduler.trackEmpty(m_empty[id]);
        }
    }

    /// Add one nonzero trigger-word mask for a scheduler; multiple edges form a union.
    void addTrigger(uint32_t scheduler, uint32_t word, QData mask) {
        assert(scheduler < m_empty.size() && word < m_wordEdges.size() && mask);
        m_wordEdges[word].push_back({mask, scheduler});
    }

    /// Ready each selected scheduler once, preserving the original ordinal order.
    template <typename T_Triggers>
    void ready(const T_Triggers& triggers) {
        selectTriggers(triggers, m_ready);
        eachSet(m_ready, [this](uint32_t id) {
            const Scheduler& entry = m_schedulers[id];
            entry.schedulerp->ready(entry.descriptionp);
        });
    }

    /// Select after Active accumulator merging, then move ALL selected queues before any resume.
    /// Late direct requests are selected through the fallback flags on the next dispatch.
    template <typename T_Triggers>
    void moveToResumeQueue(const T_Triggers& triggers) {
        selectTriggers(triggers, m_move);
        for (const uint32_t id : m_fallback) {
            if (!m_empty[id]) select(m_move, id);
        }
        if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
            for (uint32_t id = 0; id < m_schedulers.size(); ++id) select(m_move, id);
        }
        m_pending.clear();
        m_cursor = 0;
        m_resumePosition = 0;
        eachSet(m_move, [this](uint32_t id) {
            const Scheduler& entry = m_schedulers[id];
            entry.schedulerp->moveToResumeQueue(entry.descriptionp);
            m_pending.push_back(id);
        });
    }

    /// Resume through the exclusive ordinal boundary, retaining dynamic/delay scheduler barriers.
    /// Finish cleanup visits every remaining scheduler, including ones not selected by triggers.
    void resume(uint32_t end) {
        assert(m_resumePosition <= end && end <= m_schedulers.size());
        while (m_resumePosition < end) {
            if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
                for (; m_resumePosition < end; ++m_resumePosition) {
                    const Scheduler& entry = m_schedulers[m_resumePosition];
                    entry.schedulerp->resume(entry.descriptionp);
                }
                while (m_cursor < m_pending.size() && m_pending[m_cursor] < end) ++m_cursor;
                return;
            }
            if (m_cursor == m_pending.size() || m_pending[m_cursor] >= end) {
                m_resumePosition = end;
                return;
            }
            const uint32_t id = m_pending[m_cursor++];
            m_resumePosition = id + 1;
            const Scheduler& entry = m_schedulers[id];
            entry.schedulerp->resume(entry.descriptionp);
        }
    }
};

#endif  // VERILATOR_VERILATED_TRIGGER_REGISTRY_H_
