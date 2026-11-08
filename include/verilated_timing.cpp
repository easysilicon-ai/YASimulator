// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2001-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//=========================================================================
///
/// \file
/// \brief Verilated timing implementation code
///
/// This file must be compiled and linked against all Verilated objects
/// that use timing features.
///
/// See the internals documentation docs/internals.rst for details.
///
//=========================================================================

#include "verilated_timing.h"

//======================================================================
// VlCoroutineHandle:: Methods

void VlCoroutineHandle::resume() {
    VlProcessScheduler* const schedulerp = m_process ? m_process->schedulerp() : nullptr;
    if (schedulerp && !schedulerp->resuming()) {
        schedulerp->schedule(std::move(*this));
        return;
    }
    resumeInternal();
}

void VlCoroutineHandle::resumeInternal() {
    // Only null if we have a fork..join_any and one of the other child processes resumed the
    // main process
    if (VL_LIKELY(m_coro)) {
        VL_DEBUG_IF(VL_DBG_MSGF("             Resuming: "); dump(););
        if (m_process) {  // If process state is managed with std::process
            if (m_process->state() == VlProcess::KILLED && !m_resumeKilled) {
                m_coro.destroy();
            } else if (m_process->state() == VlProcess::SUSPENDED) {
                m_process->suspendedCoroutine(m_coro.address(), [](void* corop) {
                    std::coroutine_handle<>::from_address(corop).destroy();
                });
            } else {
                m_process->state(VlProcess::RUNNING);
                VlProcess::currentp(m_process.get());
                m_coro();
                VlProcess::currentp(nullptr);
            }
        } else {
            VlProcess::currentp(nullptr);
            m_coro();
        }
        m_coro = nullptr;
    }
}

#ifdef VL_DEBUG
void VlCoroutineHandle::dump() const {
    VL_PRINTF("Process waiting at %s:%d\n", m_fileline.filename(), m_fileline.lineno());
}
#endif

//======================================================================
// VlProcessScheduler:: Methods

VlProcessScheduler::~VlProcessScheduler() {
    // Move the map aside because killing a process releases it from this scheduler.
    decltype(m_retainedProcesses) retainedProcesses;
    retainedProcesses.swap(m_retainedProcesses);
    for (const auto& process : retainedProcesses) process.second->disable();
}

void VlProcessScheduler::schedule(VlCoroutineHandle&& coroutine) {
    m_queue.emplace_back(std::move(coroutine));
}

void VlProcessScheduler::retain(const VlProcessRef& processp) {
    m_retainedProcesses.emplace(processp.get(), processp);
}

void VlProcessScheduler::release(VlProcess* processp) { m_retainedProcesses.erase(processp); }

void VlProcessScheduler::resume() {
    m_resuming = true;
    std::vector<VlCoroutineHandle> coroutines;
    coroutines.swap(m_queue);
    VL_DEBUG_IF(VL_DBG_MSGF("         Resuming process-region queue (%zu processes)\n",
                            coroutines.size()););
    for (VlCoroutineHandle& coroutine : coroutines) coroutine.resumeInternal();
    m_resuming = false;
}

//======================================================================
// VlDelayScheduler:: Methods

void VlDelayScheduler::resume() {
#ifdef VL_DEBUG
    VL_DEBUG_IF(dump(); VL_DBG_MSGF("         Resuming delayed processes\n"););
#endif
    if (VL_UNLIKELY(m_context.gotFinish())) {
        m_queue.clear();
        m_zeroDelayed.clear();
        m_zeroDelayesSwap.clear();
        return;
    }
    bool resumed = false;

    while (!m_queue.empty() && (m_queue.cbegin()->first == m_context.time())) {
        VlCoroutineHandle handle = std::move(m_queue.begin()->second);
        m_queue.erase(m_queue.begin());
        handle.resume();
        resumed = true;
    }

    if (!resumed) {
        if (m_context.time() == 0) {
            // Nothing was scheduled at time 0, but resume() got called due to --x-initial-edge
            return;
        }

        VL_FATAL_MT(__FILE__, __LINE__, "",
                    "%Error: Encountered process that should've been resumed at an "
                    "earlier simulation time. Missed a time slot?\n");
    }
}

void VlDelayScheduler::resumeZeroDelay() {
    if (VL_UNLIKELY(m_context.gotFinish())) {
        m_zeroDelayed.clear();
        m_zeroDelayesSwap.clear();
        return;
    }
    m_zeroDelayesSwap.swap(m_zeroDelayed);
    for (VlCoroutineHandle& handle : m_zeroDelayesSwap) handle.resume();
    m_zeroDelayesSwap.clear();
}

uint64_t VlDelayScheduler::nextTimeSlot() const {
    if (!m_queue.empty()) return m_queue.cbegin()->first;
    if (m_zeroDelayed.empty())
        VL_FATAL_MT(__FILE__, __LINE__, "", "There is no next time slot scheduled");
    return m_context.time();
}

#ifdef VL_DEBUG
void VlDelayScheduler::dump() const {
    if (m_queue.empty() && m_zeroDelayed.empty()) {
        VL_DBG_MSGF("         No delayed processes:\n");
    } else {
        VL_DBG_MSGF("         Delayed processes:\n");
        for (const auto& susp : m_zeroDelayed) {
            VL_DBG_MSGF("             Awaiting #0-delayed resumption, "
                        "time () %" PRIu64 ": ",
                        m_context.time());
            susp.dump();
        }
        for (const auto& susp : m_queue) {
            VL_DBG_MSGF("             Awaiting time %" PRIu64 ": ", susp.first);
            susp.second.dump();
        }
    }
}
#endif

//======================================================================
// VlTriggerScheduler:: Methods

void VlTriggerScheduler::resume(const char* eventDescription) {
#ifdef VL_DEBUG
    VL_DEBUG_IF(dump(eventDescription);
                VL_DBG_MSGF("         Resuming processes waiting for %s\n", eventDescription););
#endif
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_toResume.clear();
        m_fired.clear();
        m_awaiting.clear();
        updateEmptyFlags();
        return;
    }
    for (VlCoroutineHandle& coro : m_toResume) coro.resume();
    m_toResume.clear();
}

void VlTriggerScheduler::moveToResumeQueue(const char* eventDescription) {
#ifdef VL_DEBUG
    if (!m_fired.empty()) {
        VL_DEBUG_IF(VL_DBG_MSGF("         Moving to resume queue processes waiting for %s:\n",
                                eventDescription);
                    for (const auto& susp
                         : m_fired) {
                        VL_DBG_MSGF("           - ");
                        susp.dump();
                    });
    }
#endif
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_toResume.clear();
        m_fired.clear();
        updateEmptyFlags();
        return;
    }
    std::swap(m_fired, m_toResume);
    updateEmptyFlags();
}

void VlTriggerScheduler::ready(const char* eventDescription) {
#ifdef VL_DEBUG
    if (!m_awaiting.empty()) {
        VL_DEBUG_IF(
            VL_DBG_MSGF("         Committing processes waiting for %s:\n", eventDescription);
            for (const auto& susp
                 : m_awaiting) {
                VL_DBG_MSGF("           - ");
                susp.dump();
            });
    }
#endif
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_fired.clear();
        m_awaiting.clear();
        updateEmptyFlags();
        return;
    }
    const size_t expectedSize = m_fired.size() + m_awaiting.size();
    if (m_fired.capacity() < expectedSize) m_fired.reserve(expectedSize * 2);
    m_fired.insert(m_fired.end(), std::make_move_iterator(m_awaiting.begin()),
                   std::make_move_iterator(m_awaiting.end()));
    m_awaiting.clear();
}

#ifdef VL_DEBUG
void VlTriggerScheduler::dump(const char* eventDescription) const {
    if (m_toResume.empty()) {
        VL_DBG_MSGF("         No process to resume waiting for %s\n", eventDescription);
    } else {
        for (const auto& susp : m_toResume) {
            VL_DBG_MSGF("         Processes to resume waiting for %s:\n", eventDescription);
            VL_DBG_MSGF("           - ");
            susp.dump();
        }
    }
    if (!m_fired.empty()) {
        VL_DBG_MSGF("         Triggered processes waiting for %s:\n", eventDescription);
        for (const auto& susp : m_awaiting) {
            VL_DBG_MSGF("           - ");
            susp.dump();
        }
    }
    if (!m_awaiting.empty()) {
        VL_DBG_MSGF("         Not triggered processes waiting for %s:\n", eventDescription);
        for (const auto& susp : m_awaiting) {
            VL_DBG_MSGF("           - ");
            susp.dump();
        }
    }
}
#endif

//======================================================================
// VlDynamicTriggerScheduler:: Methods

bool VlDynamicTriggerScheduler::evaluate() {
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_anyTriggered = false;
        m_sampling.clear();
        m_suspended.clear();
        m_evaluated.clear();
        m_triggered.clear();
        m_post.clear();
        return false;
    }
    const QData currentTime = VL_TIME_Q();
    if (!m_samplingTimeValid || m_samplingTime != currentTime) {
        m_samplingTimeValid = true;
        m_samplingTime = currentTime;
        VlCoroutineVec sampling;
        std::swap(m_sampling, sampling);
        for (auto& coro : sampling) coro.resumeInternal();
    }
    m_anyTriggered = false;
    VL_DEBUG_IF(dump(););
    std::swap(m_suspended, m_evaluated);
    for (auto& coro : m_evaluated) coro.resumeInternal();
    m_evaluated.clear();
    return m_anyTriggered;
}

void VlDynamicTriggerScheduler::doPostUpdates() {
    VL_DEBUG_IF(if (!m_post.empty())
                    VL_DBG_MSGF("         Doing post updates for processes:\n");  //
                for (const auto& susp
                     : m_post) {
                    VL_DBG_MSGF("           - ");
                    susp.dump();
                });
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_post.clear();
        return;
    }
    for (auto& coro : m_post) coro.resumeInternal();
    m_post.clear();
}

void VlDynamicTriggerScheduler::resume() {
    VL_DEBUG_IF(if (!m_triggered.empty()) VL_DBG_MSGF("         Resuming processes:\n");  //
                for (const auto& susp
                     : m_triggered) {
                    VL_DBG_MSGF("           - ");
                    susp.dump();
                });
    if (VL_UNLIKELY(Verilated::threadContextp()->gotFinish())) {
        m_triggered.clear();
        return;
    }
    for (auto& coro : m_triggered) coro.resume();
    m_triggered.clear();
}

#ifdef VL_DEBUG
void VlDynamicTriggerScheduler::dump() const {
    if (m_suspended.empty()) {
        VL_DBG_MSGF("         No suspended processes waiting for dynamic trigger evaluation\n");
    } else {
        for (const auto& susp : m_suspended) {
            VL_DBG_MSGF("         Suspended processes waiting for dynamic trigger evaluation:\n");
            VL_DBG_MSGF("           - ");
            susp.dump();
        }
    }
}
#endif

//======================================================================
// VlForkSync:: Methods

void VlProcess::forkSyncOnKill(VlForkSyncState* forkSyncp) {
    m_forkSyncOnKillp = forkSyncp;
    m_forkSyncOnKillDone = false;
}

void VlProcess::forkSyncOnKillClear(VlForkSyncState* forkSyncp) {
    if (m_forkSyncOnKillp != forkSyncp) return;
    m_forkSyncOnKillp = nullptr;
    m_forkSyncOnKillDone = false;
}

void VlProcess::flushDeferredAssertions() {
    // Disabling a child can destroy another child, so retain them while iterating.
    const std::vector<VlProcessRef> children = childrenSnapshot();
    for (const VlProcessRef& childp : children) {
        if (childp->deferredAssertionReport() && !childp->completed()) childp->disable();
    }
}

void VlProcess::suspendedCoroutine(void* corop, void (*deleterp)(void*)) {
    if (VL_UNLIKELY(m_suspendedCorop)) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "Process already owns a suspended coroutine");
    }
    m_suspendedCorop = corop;
    m_suspendedDeleterp = deleterp;
    if (m_schedulerp) m_schedulerp->retain(shared_from_this());
}

void VlProcess::foreverCoroutine(void* corop, void (*deleterp)(void*)) {
    if (VL_UNLIKELY(m_foreverCorop)) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "Process already owns a wait(0) coroutine");
    }
    m_foreverCorop = corop;
    m_foreverDeleterp = deleterp;
    if (m_schedulerp) m_schedulerp->retain(shared_from_this());
}

void VlProcess::resume() {
    if (m_state != SUSPENDED) return;
    m_state = m_suspendedCorop ? WAITING : m_stateBeforeSuspend;
    if (!m_suspendedCorop) return;
    const std::coroutine_handle<> coro
        = std::coroutine_handle<>::from_address(std::exchange(m_suspendedCorop, nullptr));
    m_suspendedDeleterp = nullptr;
    VlCoroutineHandle handle{coro, shared_from_this(), VlFileLineDebug{}};
    if (m_schedulerp) m_schedulerp->release(this);
    if (VL_LIKELY(m_schedulerp)) {
        m_schedulerp->schedule(std::move(handle));
    } else {
        // Processes with timing controls are assigned a region scheduler by generated code.
        // Keep this fallback for hand-written users of the public runtime API.
        handle.resumeInternal();
    }
}

void VlProcess::state(int s) {
    // Dynamic waits repeatedly switch between RUNNING and WAITING.
    if (VL_LIKELY(s != KILLED)) {
        m_state = s;
        return;
    }
    // A kill callback can release the last external reference to this process.
    const VlProcessRef selfp = (s == KILLED) ? shared_from_this() : VlProcessRef{};
    static_cast<void>(selfp);
    if (s == KILLED && m_state != KILLED && m_state != FINISHED && m_forkSyncOnKillp
        && !m_forkSyncOnKillDone) {
        m_forkSyncOnKillDone = true;
        m_state = s;
        m_forkSyncOnKillp->done();
    } else if (s != KILLED || m_state != FINISHED) {
        // Killing an already finished process is a no-op (IEEE 1800-2023 9.7)
        m_state = s;
    }
    if (s == KILLED) {
        if (m_state == KILLED) {
            if (m_suspendedCorop) {
                m_suspendedDeleterp(m_suspendedCorop);
                m_suspendedCorop = nullptr;
                m_suspendedDeleterp = nullptr;
            }
            if (m_foreverCorop) {
                m_foreverDeleterp(m_foreverCorop);
                m_foreverCorop = nullptr;
                m_foreverDeleterp = nullptr;
            }
            if (m_schedulerp) m_schedulerp->release(this);
        }
        // Kill cascades to all descendant processes (IEEE 1800-2023 9.7).
        // A callback from one child can destroy another. Retain the entire snapshot.
        const std::vector<VlProcessRef> children = childrenSnapshot();
        for (const VlProcessRef& childp : children) childp->state(KILLED);
    }
}

VlForkSyncState::~VlForkSyncState() {
    for (const VlProcessRef& processp : m_onKillProcessps) processp->forkSyncOnKillClear(this);
}

void VlForkSync::onKill(VlProcessRef process) {
    if (!process) return;
    m_state->m_onKillProcessps.emplace_back(process);
    process->forkSyncOnKill(m_state.get());
}

void VlForkSyncState::done(const char* filename, int lineno) {
    VL_DEBUG_IF(VL_DBG_MSGF("             Process forked at %s:%d finished\n", filename, lineno););
    if (!m_inited) {
        ++m_pendingDones;
        return;
    }
    if (m_counter > 0) m_counter--;
    if (m_counter != 0) return;
    if (m_inDone) {
        m_resumePending = true;
        return;
    }
    m_inDone = true;
    do {
        m_resumePending = false;
        m_susp.resume();
    } while (m_resumePending && m_inited && m_counter == 0);
    m_inDone = false;
}

//======================================================================
// VlCoroutine:: Methods

VlCoroutine::VlPromise::~VlPromise() {
    // Indicate to the return object that the coroutine has finished or been destroyed
    if (m_corop) m_corop->m_promisep = nullptr;
    // If there is a continuation, destroy it
    if (m_continuation) m_continuation.destroy();
}

std::suspend_never VlCoroutine::VlPromise::final_suspend() noexcept {
    // Indicate to the return object that the coroutine has finished
    if (m_corop) {
        m_corop->m_promisep = nullptr;
        // Forget the return value, we won't need it and it won't be able to let us know if
        // it's destroyed
        m_corop = nullptr;
    }
    // If there is a continuation, resume it
    if (m_continuation) {
        m_continuation();
        m_continuation = nullptr;
    }
    return {};
}
