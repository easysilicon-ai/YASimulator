// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Lower static trigger scheduler dispatch to indexed runtime metadata
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Sched.h"
#include "V3Stats.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {
namespace {

// Unknown scheduler references and direct ready requests retain a producer-maintained empty
// flag. Constant-false trigger awaits are covered by their ordinary trigger masks. Analyze
// every emitted function body once; calls need no expansion because bodies are in the netlist.
class RegistryFallbackVisitor final : public VNVisitorConst {
    const std::unordered_map<const AstVarScope*, uint32_t>& m_ids;
    std::vector<bool>& m_fallback;
    const std::unordered_set<const AstCMethodHard*>& m_coveredReady;
    uint64_t m_coveredCalls = 0;
    std::unordered_set<const AstNodeVarRef*> m_classified;

    void visit(AstCMethodHard* const nodep) override {
        if (nodep->method() == VCMethod::SCHED_REGISTRY_ADD_SCHEDULER) {
            // Registry initialization retains a reference; it does not arm a queue.
            if (const AstNodeVarRef* const refp = VN_CAST(nodep->pinsp(), NodeVarRef)) {
                m_classified.emplace(refp);
            }
        }
        if (const AstNodeVarRef* const refp = VN_CAST(nodep->fromp(), NodeVarRef)) {
            const auto it = m_ids.find(refp->varScopep());
            if (it != m_ids.end()) {
                bool known = true;
                switch (nodep->method()) {
                case VCMethod::SCHED_TRIGGER: {
                    const AstConst* const readyp = VN_CAST(nodep->pinsp(), Const);
                    if (!readyp || !readyp->isZero()) m_fallback[it->second] = true;
                    break;
                }
                case VCMethod::SCHED_READY:
                    // Only calls constructed with a matching accumulator update are covered.
                    // The caller merges that accumulator before indexed move selection.
                    if (m_coveredReady.count(nodep))
                        ++m_coveredCalls;
                    else
                        m_fallback[it->second] = true;
                    break;
                case VCMethod::SCHED_EMPTY:
                case VCMethod::SCHED_MOVE_TO_RESUME_QUEUE:
                case VCMethod::SCHED_RESUME:
                case VCMethod::SCHED_TRACK_EMPTY: break;
                default: known = false; break;
                }
                if (known) m_classified.emplace(refp);
            }
        }
        iterateChildrenConst(nodep);
    }
    void visit(AstNodeVarRef* const nodep) override {
        const auto it = m_ids.find(nodep->varScopep());
        if (it != m_ids.end() && !m_classified.count(nodep)) m_fallback[it->second] = true;
    }
    void visit(AstNode* const nodep) override { iterateChildrenConst(nodep); }

public:
    RegistryFallbackVisitor(AstNetlist* const netlistp,
                            const std::unordered_map<const AstVarScope*, uint32_t>& ids,
                            std::vector<bool>& fallback,
                            const std::unordered_set<const AstCMethodHard*>& coveredReady)
        : m_ids{ids}
        , m_fallback{fallback}
        , m_coveredReady{coveredReady} {
        iterateConst(netlistp);
    }
    uint64_t coveredCalls() const { return m_coveredCalls; }
};

struct RegistryScheduler final {
    AstVarScope* schedulerp;
    AstNodeExpr* descriptionp;
    std::map<uint32_t, uint64_t> masks;
};

std::map<uint32_t, uint64_t> registryMasks(const AstSenTree* const sentreep,
                                           const AstVarScope* const triggersp) {
    std::map<uint32_t, uint64_t> result;
    for (const AstSenItem* senp = sentreep->sensesp(); senp;
         senp = VN_AS(senp->nextp(), SenItem)) {
        UASSERT_OBJ(senp->edgeType() == VEdgeType::ET_TRUE, senp,
                    "Expected remapped timing sensitivity");
        const AstAnd* const andp = VN_AS(senp->sensp(), And);
        const AstConst* const maskp = VN_AS(andp->lhsp(), Const);
        const AstArraySel* const arrayp = VN_AS(andp->rhsp(), ArraySel);
        UASSERT_OBJ(VN_AS(arrayp->fromp(), VarRef)->varScopep() == triggersp, arrayp,
                    "Timing registry must use the original Active trigger vector");
        const uint32_t word = VN_AS(arrayp->bitp(), Const)->toUInt();
        result[word] |= maskp->num().toUQuad();
    }
    return result;
}

}  // namespace

AstNodeStmt* TimingKit::registryCall(VCMethod method, AstNodeExpr* const argsp) const {
    AstCMethodHard* const callp = new AstCMethodHard{
        m_registryp->fileline(),
        new AstVarRef{m_registryp->fileline(), m_registryp, VAccess::READWRITE}, method, argsp};
    callp->dtypeSetVoid();
    return callp->makeStmt();
}

void TimingKit::createRegistry(AstNetlist* const netlistp, AstCFunc* const initFuncp,
                               AstVarScope* const triggersp) {
    // Small models retain direct calls; metadata and indirect dispatch are intended for
    // large scheduler populations where scanning every empty queue dominates execution.
    static constexpr size_t MIN_SCHEDULERS = 64;
    std::vector<RegistryScheduler> schedulers;
    std::unordered_map<const AstVarScope*, uint32_t> ids;
    for (const auto& pair : m_lbs) {
        AstActive* const activep = pair.second;
        const AstCMethodHard* const resumep
            = VN_AS(VN_AS(activep->stmtsp(), StmtExpr)->exprp(), CMethodHard);
        AstVarScope* const schedulerp = VN_AS(resumep->fromp(), VarRef)->varScopep();
        if (!schedulerp->dtypep()->basicp()->isTriggerScheduler()) continue;
        const uint32_t id = static_cast<uint32_t>(schedulers.size());
        UASSERT_OBJ(ids.emplace(schedulerp, id).second, schedulerp,
                    "Expected one global timing active per static scheduler");
        schedulers.push_back(
            {schedulerp, resumep->pinsp(), registryMasks(activep->sentreep(), triggersp)});
    }
    if (schedulers.size() < MIN_SCHEDULERS) return;
    FileLine* const flp = netlistp->fileline();
    AstScope* const scopep = netlistp->topScopep()->scopep();
    AstCDType* const dtypep = new AstCDType{flp, "VlTriggerSchedulerRegistry"};
    netlistp->typeTablep()->addTypesp(dtypep);
    m_registryp = scopep->createTemp("__VtriggerRegistry", dtypep);
    m_registryp->varp()->isInternal(true);
    m_registryp->varp()->noReset(true);
    m_registryTriggersp = triggersp;
    m_registrySchedulers = static_cast<uint32_t>(schedulers.size());
    uint32_t words = 0;
    uint64_t edges = 0;
    for (const RegistryScheduler& scheduler : schedulers) {
        UASSERT_OBJ(!scheduler.masks.empty(), scheduler.schedulerp,
                    "Static timing scheduler must have trigger masks");
        words = std::max(words, scheduler.masks.rbegin()->first + 1);
        edges += scheduler.masks.size();
    }
    AstNodeExpr* const initArgsp = new AstConst{flp, m_registrySchedulers};
    initArgsp->addNext(new AstConst{flp, words});
    initFuncp->addStmtsp(registryCall(VCMethod::SCHED_REGISTRY_INITIALIZE, initArgsp));
    for (uint32_t id = 0; id < schedulers.size(); ++id) {
        const RegistryScheduler& scheduler = schedulers[id];
        AstNodeExpr* const argsp = new AstVarRef{flp, scheduler.schedulerp, VAccess::READWRITE};
        AstConst* const fallbackp = new AstConst{flp, 0U};
        argsp->addNext(fallbackp);
        m_registryFallbackps.emplace_back(scheduler.schedulerp, fallbackp);
        if (scheduler.descriptionp) argsp->addNext(scheduler.descriptionp->cloneTree(false));
        initFuncp->addStmtsp(registryCall(VCMethod::SCHED_REGISTRY_ADD_SCHEDULER, argsp));
        for (const auto& mask : scheduler.masks) {
            AstNodeExpr* const edgeArgsp = new AstConst{flp, id};
            edgeArgsp->addNext(new AstConst{flp, mask.first});
            edgeArgsp->addNext(new AstConst{flp, AstConst::Unsized64{}, mask.second});
            initFuncp->addStmtsp(registryCall(VCMethod::SCHED_REGISTRY_ADD_TRIGGER, edgeArgsp));
        }
    }
    V3Stats::addStat("Scheduling, indexed trigger schedulers", schedulers.size());
    V3Stats::addStat("Scheduling, indexed trigger mask edges", edges);
}

// Before-await hooks are generated after resume lowering. Finalize here so their ready calls
// are classified from construction evidence, while true/unclassified arming still falls back.
void TimingKit::finalizeRegistry(AstNetlist* const netlistp,
                                 const std::vector<AstCMethodHard*>& coveredReadyCalls) {
    if (!m_registryp) return;
    std::unordered_map<const AstVarScope*, uint32_t> ids;
    for (uint32_t id = 0; id < m_registryFallbackps.size(); ++id) {
        ids.emplace(m_registryFallbackps[id].first, id);
    }
    std::vector<bool> fallback(ids.size(), false);
    const std::unordered_set<const AstCMethodHard*> covered{coveredReadyCalls.begin(),
                                                            coveredReadyCalls.end()};
    const RegistryFallbackVisitor visitor{netlistp, ids, fallback, covered};
    uint64_t fallbacks = 0;
    VNDeleter deleter;
    for (uint32_t id = 0; id < m_registryFallbackps.size(); ++id) {
        AstConst* const oldp = m_registryFallbackps[id].second;
        oldp->replaceWith(new AstConst{oldp->fileline(), fallback[id] ? 1U : 0U});
        deleter.pushDeletep(oldp);
        fallbacks += fallback[id];
    }
    m_registryFallbackps.clear();
    V3Stats::addStat("Scheduling, indexed trigger covered ready calls", visitor.coveredCalls());
    V3Stats::addStat("Scheduling, indexed trigger fallback schedulers", fallbacks);
}

}  // namespace V3Sched
