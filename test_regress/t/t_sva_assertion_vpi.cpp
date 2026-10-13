// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Assertion VPI static discovery
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "verilated_vpi.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

extern "C" int mon_metrics(const char* fullnamep, uint64_t attempts, uint64_t successes,
                           uint64_t failures, uint64_t vacuous, uint64_t disabled,
                           uint64_t killed);
extern "C" int mon_reset_metrics(const char* fullnamep);

static int check_discovery() {
    const std::map<std::string, PLI_INT32> expected{{"a_named", vpiAssert},
                                                    {"c_named", vpiCover},
                                                    {"control_named", vpiAssert},
                                                    {"ia_named", vpiImmediateAssert},
                                                    {"fixed_outcome_named", vpiAssert},
                                                    {"ic_named", vpiImmediateCover},
                                                    {"im_named", vpiImmediateAssume},
                                                    {"kill_named", vpiAssert},
                                                    {"m_named", vpiAssume},
                                                    {"liveness_named", vpiAssert},
                                                    {"outcome_named", vpiAssert},
                                                    {"r_named", vpiRestrict},
                                                    {"reset_named", vpiAssert},
                                                    {"reset_past_named", vpiAssert},
                                                    {"step_named", vpiAssert},
                                                    {"step_range_named", vpiAssert}};
    std::map<std::string, PLI_INT32> found;
    vpiHandle iteratorp = vpi_iterate(vpiAssertion, nullptr);
    if (!iteratorp) return __LINE__;
    while (vpiHandle assertionp = vpi_scan(iteratorp)) {
        const char* const fullnamep = vpi_get_str(vpiFullName, assertionp);
        const char* const namep = vpi_get_str(vpiName, assertionp);
        if (fullnamep && std::strstr(fullnamep, "u_leaf.") && namep) {
            found.emplace(namep, vpi_get(vpiType, assertionp));
            const char* const filep = vpi_get_str(vpiFile, assertionp);
            if (!filep || !std::strstr(filep, "t_sva_assertion_vpi.v")) return __LINE__;
            if (vpi_get(vpiLineNo, assertionp) <= 0) return __LINE__;
            if (vpi_get(vpiColumn, assertionp) <= 0) return __LINE__;
            vpiHandle scopep = vpi_handle(vpiScope, assertionp);
            if (!scopep) return __LINE__;
            const char* const scopeNamep = vpi_get_str(vpiFullName, scopep);
            if (!scopeNamep || !std::strstr(scopeNamep, "u_leaf")) return __LINE__;
            vpi_release_handle(scopep);
        }
        vpi_release_handle(assertionp);
    }
    if (found != expected) return __LINE__;

    const std::map<std::string, PLI_INT32> classExpected{
        {"$unit.sva_vpi_class.class_concurrent", vpiAssert},
        {"$unit.sva_vpi_class.class_named", vpiImmediateAssert}};
    for (const auto& pair : classExpected) {
        vpiHandle assertionp
            = vpi_handle_by_name(const_cast<PLI_BYTE8*>(pair.first.c_str()), nullptr);
        if (!assertionp || vpi_get(vpiType, assertionp) != pair.second) return __LINE__;
        vpi_release_handle(assertionp);
    }

    vpiHandle leafp = vpi_handle_by_name(const_cast<PLI_BYTE8*>("t.u_leaf"), nullptr);
    if (!leafp) return __LINE__;
    iteratorp = vpi_iterate(vpiAssertion, leafp);
    if (!iteratorp) return __LINE__;
    unsigned count = 0;
    while (vpiHandle assertionp = vpi_scan(iteratorp)) {
        ++count;
        vpi_release_handle(assertionp);
    }
    if (count != expected.size()) return __LINE__;

    vpiHandle namedp = vpi_handle_by_name(const_cast<PLI_BYTE8*>("a_named"), leafp);
    if (!namedp || vpi_get(vpiType, namedp) != vpiAssert) return __LINE__;
    vpi_release_handle(namedp);
    vpi_release_handle(leafp);
    return 0;
}

static int startupStatus = -1;
static int callbackStatus = 0;
static std::map<PLI_INT32, unsigned> callbackCounts;
static vpiHandle enableCallbackp = nullptr;

struct OutcomeTracker final {
    const char* fullnamep;
    bool delayed;
    std::map<PLI_INT32, unsigned> counts;
    std::multiset<uint64_t> liveStarts;
};

static OutcomeTracker immediateTracker{"t.u_leaf.ia_named", false, {}, {}};
static OutcomeTracker directTracker{"t.u_metric.metric_named", false, {}, {}};
static OutcomeTracker fixedTracker{"t.u_leaf.fixed_outcome_named", true, {}, {}};
static OutcomeTracker killTracker{"t.u_leaf.kill_named", true, {}, {}};
static OutcomeTracker processTracker{"t.u_leaf.outcome_named", true, {}, {}};
static OutcomeTracker livenessTracker{"t.u_leaf.liveness_named", false, {}, {}};
static void final_check();

struct StepTracker final {
    const char* fullnamep;
    std::map<PLI_INT32, unsigned> counts;
};

static StepTracker stepTracker{"t.u_leaf.step_named", {}};
static StepTracker killStepTracker{"t.u_leaf.kill_named", {}};
static StepTracker resetStepTracker{"t.u_leaf.reset_named", {}};
static StepTracker disableStepTracker{"t.u_leaf.fixed_outcome_named", {}};
static bool activeStepControlChecked = false;

struct CallbackExpected final {
    PLI_INT32 reason;
    const char* fullnamep;
};

static CallbackExpected disableExpected{cbAssertionDisable, "t.u_leaf.control_named"};
static CallbackExpected enableExpected{cbAssertionEnable, "t.u_leaf.control_named"};
static CallbackExpected resetExpected{cbAssertionReset, "t.u_leaf.reset_named"};
static CallbackExpected resetPastExpected{cbAssertionReset, "t.u_leaf.reset_past_named"};
static CallbackExpected lockExpected{cbAssertionLock, "t.u_leaf.control_named"};
static CallbackExpected unlockExpected{cbAssertionUnlock, "t.u_leaf.control_named"};
static CallbackExpected enablePassExpected{cbAssertionEnablePassAction, "t.u_leaf.control_named"};
static CallbackExpected disablePassExpected{cbAssertionDisablePassAction,
                                            "t.u_leaf.control_named"};
static CallbackExpected enableFailExpected{cbAssertionEnableFailAction, "t.u_leaf.control_named"};
static CallbackExpected disableFailExpected{cbAssertionDisableFailAction,
                                            "t.u_leaf.control_named"};
static CallbackExpected enableNonvacuousExpected{cbAssertionEnableNonvacuousAction,
                                                 "t.u_leaf.control_named"};
static CallbackExpected disableVacuousExpected{cbAssertionDisableVacuousAction,
                                               "t.u_leaf.control_named"};

static PLI_INT32 assertion_callback(PLI_INT32 reason, p_vpi_time cb_time, vpiHandle assertion,
                                    p_vpi_attempt_info info, PLI_BYTE8* user_data) {
    CallbackExpected* const expectedp = reinterpret_cast<CallbackExpected*>(user_data);
    if (!expectedp || reason != expectedp->reason || !assertion || info) {
        callbackStatus = __LINE__;
        return 0;
    }
    if (!cb_time || cb_time->type != vpiSimTime) {
        callbackStatus = __LINE__;
        return 0;
    }
    s_vpi_time now{vpiSimTime, 0, 0, 0.0};
    vpi_get_time(nullptr, &now);
    if (cb_time->high != now.high || cb_time->low != now.low) {
        callbackStatus = __LINE__;
        return 0;
    }
    const char* const fullnamep = vpi_get_str(vpiFullName, assertion);
    if (!fullnamep || std::strcmp(fullnamep, expectedp->fullnamep)) {
        callbackStatus = __LINE__;
        return 0;
    }
    ++callbackCounts[reason];
    return 0;
}

static uint64_t time_value(const p_vpi_time timep) {
    return (static_cast<uint64_t>(timep->high) << 32U) | timep->low;
}

static PLI_INT32 outcome_callback(PLI_INT32 reason, p_vpi_time cb_time, vpiHandle assertion,
                                  p_vpi_attempt_info info, PLI_BYTE8* user_data) {
    OutcomeTracker* const trackerp = reinterpret_cast<OutcomeTracker*>(user_data);
    if (!trackerp || !cb_time || cb_time->type != vpiSimTime || !assertion || !info
        || info->attemptStartTime.type != vpiSimTime) {
        callbackStatus = __LINE__;
        return 0;
    }
    const char* const fullnamep = vpi_get_str(vpiFullName, assertion);
    if (!fullnamep || std::strcmp(fullnamep, trackerp->fullnamep)) {
        callbackStatus = __LINE__;
        return 0;
    }
    const uint64_t now = time_value(cb_time);
    const uint64_t start = time_value(&info->attemptStartTime);
    if (start > now) {
        callbackStatus = __LINE__;
        return 0;
    }
    ++trackerp->counts[reason];
    if (reason == cbAssertionStart) {
        if (start != now) callbackStatus = __LINE__;
        trackerp->liveStarts.insert(start);
    } else if (reason == cbAssertionDisabledEvaluation) {
        if (start != now) callbackStatus = __LINE__;
        // disable iff aborts every live evaluation of this assertion instance.
        trackerp->liveStarts.clear();
    } else if (reason == cbAssertionSuccess || reason == cbAssertionFailure
               || reason == cbAssertionVacuousSuccess || reason == cbAssertionKill) {
        const auto it = trackerp->liveStarts.find(start);
        if (it == trackerp->liveStarts.end()) {
            callbackStatus = __LINE__;
            return 0;
        }
        if (trackerp->delayed && (reason == cbAssertionSuccess || reason == cbAssertionFailure)
            && start == now) {
            callbackStatus = __LINE__;
            return 0;
        }
        trackerp->liveStarts.erase(it);
    } else {
        callbackStatus = __LINE__;
    }
    return 0;
}

static PLI_INT32 step_callback(PLI_INT32 reason, p_vpi_time cb_time, vpiHandle assertion,
                               p_vpi_attempt_info info, PLI_BYTE8* user_data) {
    StepTracker* const trackerp = reinterpret_cast<StepTracker*>(user_data);
    if (!trackerp || !cb_time || cb_time->type != vpiSimTime || !assertion || !info
        || info->attemptStartTime.type != vpiSimTime || !info->detail.step) {
        callbackStatus = __LINE__;
        return 0;
    }
    if (reason != cbAssertionStepSuccess && reason != cbAssertionStepFailure) {
        callbackStatus = __LINE__;
        return 0;
    }
    const char* const fullnamep = vpi_get_str(vpiFullName, assertion);
    const p_vpi_assertion_step_info stepp = info->detail.step;
    if (!fullnamep || std::strcmp(fullnamep, trackerp->fullnamep)
        || stepp->matched_expression_count != 0 || stepp->matched_exprs
        || stepp->stateFrom == stepp->stateTo
        || time_value(&info->attemptStartTime) > time_value(cb_time)) {
        callbackStatus = __LINE__;
        return 0;
    }
    if (!activeStepControlChecked) {
        // IEEE 1800 permits selecting step mode before the attempt starts, but not after it has
        // begun.  Exercise that rule reentrantly from the first step callback, when this exact
        // attempt is unquestionably active.
        if (vpi_control(vpiAssertionDisableStep, assertion, &info->attemptStartTime) != 0) {
            callbackStatus = __LINE__;
            return 0;
        }
        s_vpi_error_info errorInfo{};
        if (!vpi_chk_error(&errorInfo) || errorInfo.level != vpiWarning || !errorInfo.message
            || !std::strstr(errorInfo.message, "cannot be modified after the attempt starts")) {
            callbackStatus = __LINE__;
            return 0;
        }
        std::printf("%%Warning: %s\n", errorInfo.message);
        activeStepControlChecked = true;
    }
    ++trackerp->counts[reason];
    return 0;
}

static vpiHandle register_assertion_callback(const char* fullnamep, PLI_INT32 reason,
                                             CallbackExpected* expectedp) {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return nullptr;
    vpiHandle callbackp = vpi_register_assertion_cb(assertionp, reason, assertion_callback,
                                                    reinterpret_cast<PLI_BYTE8*>(expectedp));
    vpi_release_handle(assertionp);
    return callbackp;
}

static int setup_outcome_callbacks(OutcomeTracker& tracker) {
    const PLI_INT32 reasons[] = {cbAssertionStart,
                                 cbAssertionSuccess,
                                 cbAssertionFailure,
                                 cbAssertionVacuousSuccess,
                                 cbAssertionDisabledEvaluation,
                                 cbAssertionKill};
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(tracker.fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    for (const PLI_INT32 reason : reasons) {
        vpiHandle callbackp = vpi_register_assertion_cb(assertionp, reason, outcome_callback,
                                                        reinterpret_cast<PLI_BYTE8*>(&tracker));
        if (!callbackp || vpi_release_handle(callbackp) != 1) return __LINE__;
    }
    vpi_release_handle(assertionp);
    return 0;
}

static int setup_step_callbacks(StepTracker& tracker) {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(tracker.fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    const PLI_INT32 reasons[] = {cbAssertionStepSuccess, cbAssertionStepFailure};
    for (const PLI_INT32 reason : reasons) {
        vpiHandle callbackp = vpi_register_assertion_cb(assertionp, reason, step_callback,
                                                        reinterpret_cast<PLI_BYTE8*>(&tracker));
        if (!callbackp || vpi_release_handle(callbackp) != 1) return __LINE__;
    }
    vpi_release_handle(assertionp);
    return 0;
}

static int check_nfa_outcome_rejected() {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>("t.u_leaf.r_named"), nullptr);
    if (!assertionp) return __LINE__;
    vpiHandle callbackp = vpi_register_assertion_cb(assertionp, cbAssertionStart, outcome_callback,
                                                    reinterpret_cast<PLI_BYTE8*>(&processTracker));
    if (callbackp) {
        vpi_release_handle(callbackp);
        vpi_release_handle(assertionp);
        return __LINE__;
    }
    s_vpi_error_info info{};
    const bool correct = vpi_chk_error(&info) && info.level == vpiWarning && info.message
                         && std::strstr(info.message, "cannot preserve exact attempt identity");
    if (correct) std::printf("%%Warning: %s\n", info.message);
    vpi_release_handle(assertionp);
    return correct ? 0 : __LINE__;
}

static bool check_warning(const char* needle) {
    s_vpi_error_info info{};
    const bool correct = vpi_chk_error(&info) && info.level == vpiWarning && info.message
                         && std::strstr(info.message, needle);
    if (correct) std::printf("%%Warning: %s\n", info.message);
    return correct;
}

static int check_invalid_assertion_vpi_calls() {
    if (vpi_register_assertion_cb(nullptr, cbAssertionStart, outcome_callback,
                                  reinterpret_cast<PLI_BYTE8*>(&processTracker))) {
        return __LINE__;
    }
    if (!check_warning("requires an assertion handle")) return __LINE__;

    vpiHandle assertionp
        = vpi_handle_by_name(const_cast<PLI_BYTE8*>("t.u_leaf.outcome_named"), nullptr);
    if (!assertionp) return __LINE__;
    if (vpi_register_assertion_cb(assertionp, cbAssertionStart, nullptr, nullptr)) return __LINE__;
    if (!check_warning("Callback function pointer is null")) return __LINE__;
    if (vpi_register_assertion_cb(assertionp, cbAssertionSysInitialized, outcome_callback,
                                  reinterpret_cast<PLI_BYTE8*>(&processTracker))) {
        return __LINE__;
    }
    if (!check_warning("Unsupported assertion callback type")) return __LINE__;
    vpi_release_handle(assertionp);

    if (vpi_control(vpiAssertionDisable, static_cast<vpiHandle>(nullptr)) != 0) return __LINE__;
    if (!check_warning("Assertion control requires an assertion handle")) return __LINE__;
    s_vpi_time attemptTime{vpiSimTime, 0, 0, 0.0};
    if (vpi_control(vpiAssertionKill, static_cast<vpiHandle>(nullptr), &attemptTime) != 0) {
        return __LINE__;
    }
    if (!check_warning("Assertion control requires an assertion handle")) return __LINE__;
    if (vpi_control(vpiCoverageReset, static_cast<vpiHandle>(nullptr)) != 0) return __LINE__;
    if (!check_warning("Assertion coverage reset requires an assertion coverage handle")) {
        return __LINE__;
    }

    if (vpi_control(vpiAssertionEnableStep, static_cast<vpiHandle>(nullptr), &attemptTime,
                    vpiAssertionClockSteps)
        != 0) {
        return __LINE__;
    }
    if (!check_warning("Assertion step control requires an assertion handle")) return __LINE__;

    assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(stepTracker.fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    s_vpi_time scaledTime{vpiScaledRealTime, 0, 0, 1.0};
    if (vpi_control(vpiAssertionKill, assertionp, &scaledTime) != 0) return __LINE__;
    if (!check_warning("Assertion kill requires a vpiSimTime attempt start time")) {
        return __LINE__;
    }
    if (vpi_control(vpiAssertionEnableStep, assertionp, &scaledTime, vpiAssertionClockSteps)
        != 0) {
        return __LINE__;
    }
    if (!check_warning("requires a vpiSimTime attempt start time")) return __LINE__;
    if (vpi_control(vpiAssertionEnableStep, assertionp, &attemptTime, 0) != 0) { return __LINE__; }
    if (!check_warning("Unsupported assertion step mode")) return __LINE__;
    vpi_release_handle(assertionp);

    assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>("t.u_leaf.step_range_named"), nullptr);
    if (!assertionp) return __LINE__;
    vpiHandle callbackp = vpi_register_assertion_cb(assertionp, cbAssertionStart, outcome_callback,
                                                    reinterpret_cast<PLI_BYTE8*>(&processTracker));
    if (!callbackp || vpi_remove_cb(callbackp) != 1) return __LINE__;
    if (vpi_control(vpiAssertionEnableStep, assertionp, &attemptTime, vpiAssertionClockSteps)
        != 0) {
        return __LINE__;
    }
    if (!check_warning("cannot preserve exact step identity")) return __LINE__;
    vpi_release_handle(assertionp);

    assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>("t.u_leaf.r_named"), nullptr);
    if (!assertionp) return __LINE__;
    if (vpi_control(vpiAssertionKill, assertionp, &attemptTime) != 0) return __LINE__;
    if (!check_warning("Assertion backend cannot select an exact attempt for kill")) {
        return __LINE__;
    }
    vpi_release_handle(assertionp);
    return 0;
}

static int setup_callbacks() {
    vpiHandle disableCallbackp = register_assertion_callback(
        disableExpected.fullnamep, disableExpected.reason, &disableExpected);
    enableCallbackp = register_assertion_callback(enableExpected.fullnamep, enableExpected.reason,
                                                  &enableExpected);
    vpiHandle resetCallbackp = register_assertion_callback(resetExpected.fullnamep,
                                                           resetExpected.reason, &resetExpected);
    vpiHandle resetPastCallbackp = register_assertion_callback(
        resetPastExpected.fullnamep, resetPastExpected.reason, &resetPastExpected);
    vpiHandle removedLockCallbackp
        = register_assertion_callback(lockExpected.fullnamep, lockExpected.reason, &lockExpected);
    const CallbackExpected* const controls[] = {
        &lockExpected,
        &unlockExpected,
        &enablePassExpected,
        &disablePassExpected,
        &enableFailExpected,
        &disableFailExpected,
        &enableNonvacuousExpected,
        &disableVacuousExpected,
    };
    if (!disableCallbackp || !enableCallbackp || !resetCallbackp || !resetPastCallbackp
        || !removedLockCallbackp) {
        return __LINE__;
    }

    // Releasing the registration handle does not remove a persistent callback.
    if (vpi_release_handle(disableCallbackp) != 1) return __LINE__;
    if (vpi_release_handle(resetCallbackp) != 1) return __LINE__;
    if (vpi_release_handle(resetPastCallbackp) != 1) return __LINE__;
    for (const CallbackExpected* const expectedp : controls) {
        vpiHandle callbackp = register_assertion_callback(
            expectedp->fullnamep, expectedp->reason, const_cast<CallbackExpected*>(expectedp));
        if (!callbackp || vpi_release_handle(callbackp) != 1) return __LINE__;
    }
    // Removing does both: unregister the callback and release its callback handle.
    if (vpi_remove_cb(removedLockCallbackp) != 1) return __LINE__;
    return 0;
}

static void startup_check() {
    startupStatus = check_discovery();
    if (startupStatus != 0) return;
    startupStatus = mon_metrics("t.u_leaf.ia_named", 0, 0, 0, 0, 0, 0);
    if (startupStatus == 0) startupStatus = setup_callbacks();
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(immediateTracker);
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(directTracker);
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(fixedTracker);
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(killTracker);
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(processTracker);
    if (startupStatus == 0) startupStatus = setup_outcome_callbacks(livenessTracker);
    if (startupStatus == 0) startupStatus = setup_step_callbacks(stepTracker);
    if (startupStatus == 0) startupStatus = setup_step_callbacks(killStepTracker);
    if (startupStatus == 0) startupStatus = setup_step_callbacks(resetStepTracker);
    if (startupStatus == 0) startupStatus = setup_step_callbacks(disableStepTracker);
    if (startupStatus == 0) startupStatus = check_nfa_outcome_rejected();
    if (startupStatus == 0) startupStatus = check_invalid_assertion_vpi_calls();
    if (startupStatus == 0 && std::atexit(final_check) != 0) startupStatus = __LINE__;
}

extern "C" {
void (*vlog_startup_routines[])() = {startup_check, nullptr};
}

extern "C" int mon_check() {
    static unsigned calls = 0;
    if (startupStatus != 0) return startupStatus;
    if (const int status = check_discovery()) return status;
    if (calls++ == 0) {
        if (mon_metrics("t.u_leaf.ia_named", 1, 1, 0, 0, 0, 0) != 0) return __LINE__;
        if (mon_reset_metrics("t.u_leaf.ia_named") != 0) return __LINE__;
        if (mon_metrics("t.u_leaf.ia_named", 0, 0, 0, 0, 0, 0) != 0) return __LINE__;
    } else {
        if (mon_metrics("t.u_metric.metric_named", 2, 1, 1, 0, 1, 0) != 0) return __LINE__;
        if (mon_reset_metrics("t.u_metric.metric_named") != 0) return __LINE__;
        if (mon_metrics("t.u_metric.metric_named", 0, 0, 0, 0, 0, 0) != 0) return __LINE__;
    }
    return 0;
}

extern "C" int mon_control(const char* fullnamep, int operation) {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    const PLI_INT32 result = vpi_control(operation, assertionp);
    vpi_release_handle(assertionp);
    return result == 1 ? 0 : __LINE__;
}

extern "C" int mon_kill_oldest(const char* fullnamep) {
    if (killTracker.liveStarts.empty()) return __LINE__;
    const uint64_t start = *killTracker.liveStarts.begin();
    s_vpi_time attemptTime{vpiSimTime, static_cast<PLI_UINT32>(start >> 32U),
                           static_cast<PLI_UINT32>(start), 0.0};
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    const PLI_INT32 result = vpi_control(vpiAssertionKill, assertionp, &attemptTime);
    vpi_release_handle(assertionp);
    return result == 1 ? 0 : __LINE__;
}

extern "C" int mon_step_control(const char* fullnamep, int delta, int enable) {
    s_vpi_time now{vpiSimTime, 0, 0, 0.0};
    vpi_get_time(nullptr, &now);
    const uint64_t start = time_value(&now) + static_cast<uint64_t>(delta);
    s_vpi_time attemptTime{vpiSimTime, static_cast<PLI_UINT32>(start >> 32U),
                           static_cast<PLI_UINT32>(start), 0.0};
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    const PLI_INT32 result = enable
                                 ? vpi_control(vpiAssertionEnableStep, assertionp, &attemptTime,
                                               vpiAssertionClockSteps)
                                 : vpi_control(vpiAssertionDisableStep, assertionp, &attemptTime);
    vpi_release_handle(assertionp);
    return result == 1 ? 0 : __LINE__;
}

extern "C" int mon_step_check(const char* fullnamep, int successes, int failures) {
    if (callbackStatus != 0) return callbackStatus;
    StepTracker* trackerp = nullptr;
    for (StepTracker* const candidatep :
         {&stepTracker, &killStepTracker, &resetStepTracker, &disableStepTracker}) {
        if (!std::strcmp(candidatep->fullnamep, fullnamep)) {
            trackerp = candidatep;
            break;
        }
    }
    if (!trackerp) return __LINE__;
    if (trackerp->counts[cbAssertionStepSuccess] != static_cast<unsigned>(successes)) {
        return __LINE__;
    }
    if (trackerp->counts[cbAssertionStepFailure] != static_cast<unsigned>(failures)) {
        return __LINE__;
    }
    return trackerp->counts.size() <= 2 ? 0 : __LINE__;
}

extern "C" int mon_callback_check(int phase) {
    if (callbackStatus != 0) return callbackStatus;
    const unsigned disableCount = phase == 0 ? 1 : 2;
    if (callbackCounts[cbAssertionDisable] != disableCount) return __LINE__;
    if (callbackCounts[cbAssertionEnable] != 1) return __LINE__;
    const unsigned resetCount = phase >= 3 ? 2 : 0;
    if (callbackCounts[cbAssertionReset] != resetCount) return __LINE__;
    const unsigned controlCount = phase >= 2 ? 1 : 0;
    if (callbackCounts[cbAssertionLock] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionUnlock] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionEnablePassAction] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionDisablePassAction] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionEnableFailAction] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionDisableFailAction] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionEnableNonvacuousAction] != controlCount) return __LINE__;
    if (callbackCounts[cbAssertionDisableVacuousAction] != controlCount) return __LINE__;
    if (phase == 0) {
        if (!enableCallbackp || vpi_remove_cb(enableCallbackp) != 1) return __LINE__;
        enableCallbackp = nullptr;
    }
    return 0;
}

static int check_outcomes(const OutcomeTracker& tracker, unsigned starts, unsigned successes,
                          unsigned failures, unsigned vacuous, unsigned disabled,
                          unsigned killed = 0, size_t live = 0) {
    if (tracker.liveStarts.size() != live) return __LINE__;
    const std::map<PLI_INT32, unsigned> expected{
        {cbAssertionStart, starts},
        {cbAssertionSuccess, successes},
        {cbAssertionFailure, failures},
        {cbAssertionVacuousSuccess, vacuous},
        {cbAssertionDisabledEvaluation, disabled},
        {cbAssertionKill, killed},
    };
    for (const auto& pair : expected) {
        const auto it = tracker.counts.find(pair.first);
        const unsigned count = it == tracker.counts.end() ? 0 : it->second;
        if (count != pair.second) return __LINE__;
    }
    return tracker.counts.size() <= expected.size() ? 0 : __LINE__;
}

extern "C" int mon_outcome_check() {
    if (callbackStatus != 0) return callbackStatus;
    if (check_outcomes(immediateTracker, 1, 1, 0, 0, 0) != 0) return __LINE__;
    if (check_outcomes(directTracker, 2, 1, 1, 0, 1) != 0) return __LINE__;
    if (check_outcomes(fixedTracker, 6, 1, 1, 3, 1) != 0) return __LINE__;
    if (check_outcomes(killTracker, 6, 1, 0, 4, 0, 1) != 0) return __LINE__;
    if (check_outcomes(processTracker, 4, 1, 1, 2, 1) != 0) return __LINE__;
    if (check_outcomes(livenessTracker, 3, 2, 0, 0, 0, 0, 1) != 0) return __LINE__;
    return 0;
}

static void final_check() {
    if (startupStatus == 0 && callbackStatus == 0
        && check_outcomes(livenessTracker, 3, 2, 1, 0, 0) == 0
        && livenessTracker.liveStarts.empty()) {
        return;
    }
    std::fprintf(stderr, "Assertion VPI liveness EOS lifecycle check failed\n");
    std::abort();
}

static uint64_t metric_count(vpiHandle coveragep, PLI_INT32 metric) {
    vpiHandle metricp = vpi_handle(metric, coveragep);
    if (!metricp) return UINT64_MAX;
    if (vpi_get(vpiType, metricp) != metric) return UINT64_MAX;
    if (vpi_get(vpiCoveredMax, metricp) != 1) return UINT64_MAX;
    const PLI_INT64 count = vpi_get64(vpiCoveredCount, metricp);
    if (vpi_get(vpiCovered, metricp) != (count != 0)) return UINT64_MAX;
    if (vpi_get(vpiCoveredCount, metricp) != count) return UINT64_MAX;
    vpi_release_handle(metricp);
    return static_cast<uint64_t>(count);
}

extern "C" int mon_metrics(const char* fullnamep, uint64_t attempts, uint64_t successes,
                           uint64_t failures, uint64_t vacuous, uint64_t disabled,
                           uint64_t killed) {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    vpiHandle coveragep = vpi_handle(vpiAssertCoverage, assertionp);
    if (!coveragep || vpi_get(vpiType, coveragep) != vpiAssertCoverage) return __LINE__;
    const std::map<PLI_INT32, uint64_t> expected{
        {vpiAssertAttemptCovered, attempts}, {vpiAssertSuccessCovered, successes},
        {vpiAssertFailureCovered, failures}, {vpiAssertVacuousSuccessCovered, vacuous},
        {vpiAssertDisableCovered, disabled}, {vpiAssertKillCovered, killed}};
    for (const auto& pair : expected) {
        if (metric_count(coveragep, pair.first) != pair.second) return __LINE__;
    }
    vpi_release_handle(coveragep);
    vpi_release_handle(assertionp);
    return 0;
}

extern "C" int mon_reset_metrics(const char* fullnamep) {
    vpiHandle assertionp = vpi_handle_by_name(const_cast<PLI_BYTE8*>(fullnamep), nullptr);
    if (!assertionp) return __LINE__;
    vpiHandle coveragep = vpi_handle(vpiAssertCoverage, assertionp);
    if (!coveragep) return __LINE__;
    const PLI_INT32 result = vpi_control(vpiCoverageReset, coveragep);
    vpi_release_handle(coveragep);
    vpi_release_handle(assertionp);
    return result == 1 ? 0 : __LINE__;
}
