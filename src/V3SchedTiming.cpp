// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Code scheduling
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
//
// Functions defined in this file are used by V3Sched.cpp to properly integrate
// static scheduling with timing features. They create external domains for
// variables, remap them to trigger vectors, and create timing resume/ready
// calls for the global eval loop. There is also a function that transforms
// forks into emittable constructs.
//
// See the internals documentation docs/internals.rst for more details.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3AstUserAllocator.h"
#include "V3EmitCBase.h"
#include "V3Sched.h"
#include "V3SchedClassMember.h"
#include "V3Stats.h"

#include <unordered_map>
#include <unordered_set>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {

//============================================================================
// Remaps external domains using the specified trigger map

TimingKit::RemappedDomains
TimingKit::remapDomains(const std::unordered_map<const AstSenTree*, AstSenTree*>& trigMap) const {
    return {m_externalDomains, trigMap};
}

const std::vector<AstSenTree*>&
TimingKit::RemappedDomains::get(const AstVarScope* const vscp) const {
    const auto variable = m_domains.m_variableGroups.find(vscp);
    if (variable == m_domains.m_variableGroups.end()) return m_empty;
    const Domains::GroupIds& ids = variable->second;
    const auto cached = m_cache.find(ids);
    if (cached != m_cache.end()) return cached->second;
    std::vector<AstSenTree*> remapped;
    if (ids.size() == 1) {
        const auto& group = m_domains.m_groups[ids.front()];
        remapped.reserve(group.size());
        for (AstSenTree* const domainp : group) remapped.push_back(m_trigMap.at(domainp));
    } else {
        // Deduplicate original domains, in the original set order, before remapping.
        // Distinct originals can map to the same trigger; retain those entries just
        // as the eager map did, including when two writer groups overlap.
        std::set<AstSenTree*> domains;
        for (const size_t id : ids) {
            const auto& group = m_domains.m_groups[id];
            domains.insert(group.begin(), group.end());
        }
        remapped.reserve(domains.size());
        for (AstSenTree* const domainp : domains) remapped.push_back(m_trigMap.at(domainp));
    }
    return m_cache.emplace(ids, std::move(remapped)).first->second;
}

//============================================================================
// Creates a timing resume call (if needed, else returns null)

AstCCall* TimingKit::createResume(AstNetlist* const netlistp) {
    if (!m_resumeFuncp) {
        if (m_lbs.empty()) return nullptr;
        // Create global resume function
        AstScope* const scopeTopp = netlistp->topScopep()->scopep();
        m_resumeFuncp = new AstCFunc{netlistp->fileline(), "_timing_resume", scopeTopp, ""};
        m_resumeFuncp->dontCombine(true);
        m_resumeFuncp->isLoose(true);
        m_resumeFuncp->isConst(false);
        m_resumeFuncp->declPrivate(true);
        scopeTopp->addBlocksp(m_resumeFuncp);

        if (m_registryp) {
            m_resumeFuncp->addStmtsp(registryCall(
                VCMethod::SCHED_MOVE_TO_RESUME_QUEUE,
                new AstVarRef{netlistp->fileline(), m_registryTriggersp, VAccess::READ}));
        } else {
            for (const auto& p : m_lbs) {
                AstActive* const activep = p.second;
                activep->foreach([this](AstCMethodHard* const exprp) {
                    if (exprp->method() != VCMethod::SCHED_RESUME) return;
                    AstNodeExpr* const fromp = exprp->fromp();
                    if (VN_AS(fromp->dtypep(), BasicDType)->keyword()
                        != VBasicDTypeKwd::TRIGGER_SCHEDULER) {
                        return;
                    }
                    AstCMethodHard* const moveToResumep = new AstCMethodHard{
                        fromp->fileline(), fromp->cloneTree(false),
                        VCMethod::SCHED_MOVE_TO_RESUME_QUEUE,
                        exprp->pinsp() ? exprp->pinsp()->cloneTree(true) : nullptr};
                    moveToResumep->dtypeSetVoid();
                    m_resumeFuncp->addStmtsp(moveToResumep->makeStmt());
                });
            }
        }

        // Put all the timing actives in the resume function
        AstIf* dlyShedIfp = nullptr;
        uint32_t staticOrdinal = 0;
        uint32_t emittedBoundary = 0;
        uint64_t segments = 0;
        VNDeleter deleter;
        const auto flushStatic = [&]() {
            if (!m_registryp || staticOrdinal == emittedBoundary) return;
            m_resumeFuncp->addStmtsp(registryCall(
                VCMethod::SCHED_RESUME, new AstConst{netlistp->fileline(), staticOrdinal}));
            emittedBoundary = staticOrdinal;
            ++segments;
        };
        for (auto& p : m_lbs) {
            AstActive* const activep = p.second;
            // Resume time delays last. For no particular reason other than
            // that's what we used to do prior to proper #0 support.
            AstVarRef* const schedrefp = VN_AS(
                VN_AS(VN_AS(activep->stmtsp(), StmtExpr)->exprp(), CMethodHard)->fromp(), VarRef);

            AstNode* const actionp = activep->stmtsp()->unlinkFrBackWithNext();
            if (schedrefp->varScopep()->dtypep()->basicp()->isDelayScheduler()) {
                dlyShedIfp = V3Sched::util::createIfFromSenTree(activep->sentreep());
                dlyShedIfp->addThensp(actionp);
            } else if (m_registryp
                       && schedrefp->varScopep()->dtypep()->basicp()->isTriggerScheduler()) {
                ++staticOrdinal;
                deleter.pushDeletep(actionp);
            } else {
                // Dynamic schedulers retain their position relative to static resume segments.
                flushStatic();
                m_resumeFuncp->addStmtsp(actionp);
            }
        }
        flushStatic();
        UASSERT_OBJ(!m_registryp || staticOrdinal == m_registrySchedulers, m_resumeFuncp,
                    "Indexed scheduler ordinal count changed during resume lowering");
        if (m_registryp) V3Stats::addStat("Scheduling, indexed trigger resume segments", segments);
        if (dlyShedIfp) m_resumeFuncp->addStmtsp(dlyShedIfp);

        // These are now spent, oispose of now empty AstActive instances
        m_lbs.deleteActives();
    }
    AstCCall* const callp = new AstCCall{m_resumeFuncp->fileline(), m_resumeFuncp};
    callp->dtypeSetVoid();
    return callp;
}

AstVarScope* TimingKit::getDelayScheduler(AstNetlist* const /*netlistp*/) {
    for (auto& p : m_lbs) {
        AstActive* const ap = p.second;
        // TODO: this triple VN_AS expression is ridiculous
        AstVarRef* const schedrefp
            = VN_AS(VN_AS(VN_AS(ap->stmtsp(), StmtExpr)->exprp(), CMethodHard)->fromp(), VarRef);
        AstVarScope* const vscp = schedrefp->varScopep();
        if (vscp->dtypep()->basicp()->isDelayScheduler()) return vscp;
    }
    // None found. Design doesn't use any time delays
    return nullptr;
}

//============================================================================
// Creates a timing ready call (if needed, else returns null)

AstCCall* TimingKit::createReady(AstNetlist* const netlistp) {
    if (!m_readyFuncp) {
        if (m_registryp) {
            AstScope* const scopeTopp = netlistp->topScopep()->scopep();
            m_readyFuncp = new AstCFunc{netlistp->fileline(), "_timing_ready", scopeTopp, ""};
            m_readyFuncp->dontCombine(true);
            m_readyFuncp->isLoose(true);
            m_readyFuncp->isConst(false);
            m_readyFuncp->declPrivate(true);
            scopeTopp->addBlocksp(m_readyFuncp);
            m_readyFuncp->addStmtsp(registryCall(
                VCMethod::SCHED_READY,
                new AstVarRef{netlistp->fileline(), m_registryTriggersp, VAccess::READ}));
        } else {
            for (auto& p : m_lbs) {
                AstActive* const activep = p.second;
                auto* const resumep
                    = VN_AS(VN_AS(activep->stmtsp(), StmtExpr)->exprp(), CMethodHard);
                UASSERT_OBJ(!resumep->nextp(), resumep, "Should be the only statement here");
                AstVarScope* const schedulerp = VN_AS(resumep->fromp(), VarRef)->varScopep();
                UASSERT_OBJ(schedulerp->dtypep()->basicp()->isDelayScheduler()
                                || schedulerp->dtypep()->basicp()->isTriggerScheduler()
                                || schedulerp->dtypep()->basicp()->isDynamicTriggerScheduler(),
                            schedulerp, "Unexpected type");
                if (!schedulerp->dtypep()->basicp()->isTriggerScheduler()) continue;
                // Create the global ready function only if we have trigger schedulers
                if (!m_readyFuncp) {
                    AstScope* const scopeTopp = netlistp->topScopep()->scopep();
                    m_readyFuncp
                        = new AstCFunc{netlistp->fileline(), "_timing_ready", scopeTopp, ""};
                    m_readyFuncp->dontCombine(true);
                    m_readyFuncp->isLoose(true);
                    m_readyFuncp->isConst(false);
                    m_readyFuncp->declPrivate(true);
                    scopeTopp->addBlocksp(m_readyFuncp);
                }

                AstSenTree* const senTreep = activep->sentreep();
                FileLine* const flp = senTreep->fileline();

                // Create an 'AstIf' sensitive to the suspending triggers
                AstIf* const ifp = V3Sched::util::createIfFromSenTree(senTreep);
                m_readyFuncp->addStmtsp(ifp);

                // Mark as ready the processes resumed on this sensitivity expression
                AstVarRef* const refp = new AstVarRef{flp, schedulerp, VAccess::READWRITE};
                AstCMethodHard* const callp = new AstCMethodHard{flp, refp, VCMethod::SCHED_READY};
                callp->dtypeSetVoid();
                if (resumep->pinsp()) callp->addPinsp(resumep->pinsp()->cloneTree(false));
                ifp->addThensp(callp->makeStmt());
            }
        }
        // We still haven't created a ready function (no trigger schedulers), return null
        if (!m_readyFuncp) return nullptr;
    }
    AstCCall* const callp = new AstCCall{m_readyFuncp->fileline(), m_readyFuncp};
    callp->dtypeSetVoid();
    return callp;
}

//============================================================================
// Creates the timing kit and marks variables written by suspendables

class AwaitVisitor final : public VNVisitor {
    // NODE STATE
    //  AstSenTree::user1()  -> bool.               Set true if the sentree has been visited.
    //  AstCFunc::user1()    -> AstUser1Allocator.  See alocator below
    const VNUser1InUse m_inuser1;

    // STATE
    const util::LogicCallTree m_callTree{v3Global.rootp()};
    const util::ClassMemberScopes m_classMemberScopes{v3Global.rootp()};
    bool m_inProcess = false;  // Are we in a process?
    bool m_gatherVars = false;  // Should we gather vars in m_writtenBySuspendable?
    AstScope* const m_scopeTopp;  // Scope at the top
    LogicByScope& m_lbs;  // Timing resume actives
    AstNodeStmt*& m_postUpdatesr;  // Post updates for the trigger eval function
    // Additional var sensitivities
    TimingKit::Domains& m_externalDomains;
    std::set<AstSenTree*> m_processDomains;  // Sentrees from the current process
    // Variables written by suspendable processes
    std::set<AstVarScope*> m_writtenBySuspendable;
    // Share each virtual target family between call sites. Separate body nodes keep
    // explicit super calls from acquiring derived overrides.
    static constexpr unsigned GATHER_VARS = 1;
    static constexpr unsigned DISPATCH = 2;
    using CFuncKey = std::pair<AstCFunc*, unsigned>;
    struct CFuncCache final {
        // Direct effects only. Copying transitive effects into every function makes a
        // recursive call chain store and repeatedly merge quadratic-size summaries.
        std::set<AstSenTree*> m_processDomains;
        std::set<AstVarScope*> m_writtenBySuspendable;
        std::vector<size_t> m_writerIds;
        size_t m_visitEpoch = 0;
        std::set<CFuncKey> m_callees;
        enum State : uint8_t { UNINITIALIZED, QUEUED, INITIALIZED } m_state = UNINITIALIZED;
    };
    AstUser1Allocator<AstCFunc, std::array<CFuncCache, 4>> m_cfuncsCache;
    CFuncCache* m_currentCachep = nullptr;
    std::set<CFuncKey> m_processCallees;
    std::vector<CFuncKey> m_pendingCFuncs;
    VDouble0 m_notInlinedWritesInSuspendableUsage;
    VDouble0 m_cachedFunctionBodies;
    VDouble0 m_cachedCallEdges;
    VDouble0 m_cachedDispatchNodes;
    VDouble0 m_storedDomainPointers;
    VDouble0 m_domainGroupMemberships;

    // Intern direct writers once, then union their IDs with an epoch array.
    // Rebuilding a tree of every transitive class field for every process
    // causes millions of repeated allocations and logarithmic insertions.
    // Domain IDs still append in the original process order for every writer.
    struct WriterEntry final {
        AstVarScope* vscp;
        TimingKit::Domains::GroupIds* groupsp;
        size_t epoch;
    };
    std::unordered_map<const AstVarScope*, size_t> m_writerIndex;
    std::vector<WriterEntry> m_writerEntries;
    std::vector<size_t> m_processWriterIds;
    size_t m_processEpoch = 0;
    VDouble0 m_denseWriterVisits;
    VDouble0 m_denseProcessEffects;

    size_t writerId(AstVarScope* const vscp) {
        const auto found = m_writerIndex.find(vscp);
        if (found != m_writerIndex.end()) return found->second;
        const size_t id = m_writerEntries.size();
        m_writerEntries.push_back({vscp, nullptr, 0});
        m_writerIndex.emplace(vscp, id);
        return id;
    }
    void appendWriter(const size_t id) {
        WriterEntry& entry = m_writerEntries[id];
        if (entry.epoch == m_processEpoch) return;
        entry.epoch = m_processEpoch;
        m_processWriterIds.push_back(id);
    }

    // METHODS
    // Add arguments to a resume() call based on arguments in the suspending call
    void addResumePins(AstCMethodHard* const resumep, AstNodeExpr* pinsp) {
        AstCExpr* const exprp = VN_CAST(pinsp, CExpr);
        AstText* const textp = VN_CAST(exprp->nodesp(), Text);
        if (textp) {
            // The first argument, vlProcess, isn't used by any of resume() methods, skip it
            if ((pinsp = VN_CAST(pinsp->nextp(), NodeExpr))) {
                resumep->addPinsp(pinsp->cloneTree(false));
            }
        } else {
            resumep->addPinsp(pinsp->cloneTree(false));
        }
    }
    void collectProcessCallEffects() {
        // Discover each reachable body once per gather mode. Calls enqueue work instead of
        // recursively visiting callees, so recursive SV methods do not consume host stack.
        while (!m_pendingCFuncs.empty()) {
            const CFuncKey key = m_pendingCFuncs.back();
            m_pendingCFuncs.pop_back();
            CFuncCache& value = m_cfuncsCache(key.first)[static_cast<size_t>(key.second)];
            UASSERT_OBJ(value.m_state == CFuncCache::QUEUED, key.first,
                        "Function body must be queued exactly once per gather mode");
            {
                VL_RESTORER(m_gatherVars);
                VL_RESTORER(m_currentCachep);
                VL_RESTORER_CLEAR(m_processDomains);
                VL_RESTORER_CLEAR(m_writtenBySuspendable);
                m_gatherVars = key.second & GATHER_VARS;
                m_currentCachep = &value;
                if (key.second & DISPATCH) {
                    visitCalledCFunc(key.first, false);
                    m_callTree.foreachOverride(key.first, [&](AstCFunc* const overridep) {
                        visitCalledCFunc(overridep, true);
                    });
                    ++m_cachedDispatchNodes;
                } else {
                    iterateChildren(key.first);
                    ++m_cachedFunctionBodies;
                }
                std::swap(m_processDomains, value.m_processDomains);
                std::swap(m_writtenBySuspendable, value.m_writtenBySuspendable);
            }
            value.m_writerIds.reserve(value.m_writtenBySuspendable.size());
            for (AstVarScope* const vscp : value.m_writtenBySuspendable) {
                value.m_writerIds.push_back(writerId(vscp));
            }
            value.m_writtenBySuspendable.clear();
            value.m_state = CFuncCache::INITIALIZED;
            m_cachedCallEdges += value.m_callees.size();
            if (debug() >= 2
                && ((static_cast<size_t>(m_cachedFunctionBodies)
                     + static_cast<size_t>(m_cachedDispatchNodes))
                        % 4096
                    == 0)) {
                UINFO(2, "Timing direct graph bodies=" << m_cachedFunctionBodies
                                                       << " dispatch=" << m_cachedDispatchNodes
                                                       << " edges=" << m_cachedCallEdges
                                                       << " pending=" << m_pendingCFuncs.size());
                std::cout.flush();
            }
        }
        // Merge direct effects once for each reachable node of this process's call graph.
        // Edges carry their gather mode: a fork can transition from ordinary to suspendable
        // traversal even within a function first reached in the ordinary mode.
        UASSERT_OBJ(m_processWriterIds.empty(), v3Global.rootp(),
                    "Previous process writer union must be empty");
        ++m_processEpoch;
        UASSERT_OBJ(m_processEpoch, v3Global.rootp(), "Writer epoch overflow");
        for (AstVarScope* const vscp : m_writtenBySuspendable) appendWriter(writerId(vscp));
        std::vector<CFuncKey> pending{m_processCallees.begin(), m_processCallees.end()};
        while (!pending.empty()) {
            const CFuncKey key = pending.back();
            pending.pop_back();
            CFuncCache& value = m_cfuncsCache(key.first)[key.second];
            if (value.m_visitEpoch == m_processEpoch) continue;
            value.m_visitEpoch = m_processEpoch;
            UASSERT_OBJ(value.m_state == CFuncCache::INITIALIZED, key.first,
                        "Reachable function body must be initialized");
            const size_t initialSize = m_processWriterIds.size();
            for (const size_t id : value.m_writerIds) appendWriter(id);
            m_denseWriterVisits += value.m_writerIds.size();
            m_notInlinedWritesInSuspendableUsage += m_processWriterIds.size() - initialSize;
            m_processDomains.insert(value.m_processDomains.begin(), value.m_processDomains.end());
            pending.insert(pending.end(), value.m_callees.begin(), value.m_callees.end());
        }
        m_processCallees.clear();
    }
    // Create an active with a timing scheduler resume() call
    void createResumeActive(AstCAwait* const awaitp) {
        auto* const methodp = VN_AS(awaitp->exprp(), CMethodHard);
        AstVarScope* const schedulerp = VN_AS(methodp->fromp(), VarRef)->varScopep();
        AstSenTree* const sentreep = awaitp->sentreep();
        FileLine* const flp = sentreep->fileline();
        // Create a resume() call on the timing scheduler
        auto* const resumep = new AstCMethodHard{
            flp, new AstVarRef{flp, schedulerp, VAccess::READWRITE}, VCMethod::SCHED_RESUME};
        resumep->dtypeSetVoid();
        if (schedulerp->dtypep()->basicp()->isTriggerScheduler()) {
            UASSERT_OBJ(methodp->pinsp(), methodp,
                        "Trigger method should have pins from V3Timing");
            // The first pin is the ready boolean, the rest (if any) should be debug info
            // See V3Timing for details
            if (AstNode* const dbginfop = methodp->pinsp()->nextp()) {
                if (methodp->pinsp()) addResumePins(resumep, static_cast<AstNodeExpr*>(dbginfop));
            }
        } else if (schedulerp->dtypep()->basicp()->isDynamicTriggerScheduler()) {
            auto* const postp = resumep->cloneTree(false);
            postp->method(VCMethod::SCHED_DO_POST_UPDATES);
            m_postUpdatesr = AstNode::addNext(m_postUpdatesr, postp->makeStmt());
        }
        // Put it in an active
        AstActive* const activep = new AstActive{flp, "_timing", sentreep};
        activep->addStmtsp(resumep->makeStmt());
        m_lbs.emplace_back(m_scopeTopp, activep);
    }
    // Record direct call edges without materializing a transitive effect set per caller.
    void visitCalledCFunc(AstCFunc* const nodep, const bool dispatch) {
        if (!m_inProcess) return;
        const CFuncKey key{nodep, (m_gatherVars ? GATHER_VARS : 0) | (dispatch ? DISPATCH : 0)};
        if (m_currentCachep)
            m_currentCachep->m_callees.emplace(key);
        else
            m_processCallees.emplace(key);
        CFuncCache& value = m_cfuncsCache(nodep)[key.second];
        if (value.m_state != CFuncCache::UNINITIALIZED) return;
        value.m_state = CFuncCache::QUEUED;
        m_pendingCFuncs.push_back(key);
    }

    // VISITORS
    void visit(AstNodeProcedure* const nodep) override {
        UASSERT_OBJ(!m_inProcess && !m_gatherVars && m_processDomains.empty()
                        && m_writtenBySuspendable.empty(),
                    nodep, "Process in process?");
        m_inProcess = true;
        m_gatherVars = nodep->isSuspendable();  // Only gather vars in a suspendable
        iterateChildren(nodep);
        collectProcessCallEffects();
        if (!m_processDomains.empty() && !m_processWriterIds.empty()) {
            const size_t id = m_externalDomains.m_groups.size();
            m_externalDomains.m_groups.emplace_back(m_processDomains.begin(),
                                                    m_processDomains.end());
            m_storedDomainPointers += m_processDomains.size();
            for (const size_t writer : m_processWriterIds) {
                WriterEntry& entry = m_writerEntries[writer];
                // References to unordered_map values survive rehashing. Bind
                // lazily so domain-free writers never create empty entries.
                if (!entry.groupsp) {
                    entry.groupsp = &m_externalDomains.m_variableGroups[entry.vscp];
                }
                entry.groupsp->push_back(id);
                ++m_domainGroupMemberships;
            }
        }
        for (const size_t id : m_processWriterIds) {
            m_writerEntries[id].vscp->varp()->setWrittenBySuspendable();
        }
        m_denseProcessEffects += m_processWriterIds.size();
        m_processWriterIds.clear();
        m_processDomains.clear();
        m_writtenBySuspendable.clear();
        m_inProcess = false;
        m_gatherVars = false;
    }
    void visit(AstFork* nodep) override {
        VL_RESTORER(m_gatherVars);
        if (m_inProcess) m_gatherVars = true;
        // If not in a process, we don't need to gather variables or domains
        iterateChildren(nodep);
    }
    void visit(AstCAwait* nodep) override {
        if (AstSenTree* const sentreep = nodep->sentreep()) {
            if (!sentreep->user1SetOnce()) createResumeActive(nodep);
            if (m_inProcess) m_processDomains.insert(sentreep);
        }
        iterateChildren(nodep);
    }
    void visit(AstMemberSel* nodep) override {
        if (m_gatherVars && nodep->access().isWriteOrRW() && !nodep->varp()->ignoreSchedWrite()) {
            if (const std::vector<AstVarScope*>* const scopesp
                = m_classMemberScopes.find(nodep->varp())) {
                m_writtenBySuspendable.insert(scopesp->begin(), scopesp->end());
            }
        }
        if (m_gatherVars && nodep->access().isWriteOrRW()) {
            if (const AstIfaceRefDType* const dtypep
                = VN_CAST(nodep->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
                if (dtypep->isVirtual()) nodep->varp()->setWrittenBySuspendable();
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        if (m_gatherVars && nodep->access().isWriteOrRW() && !nodep->varp()->ignoreSchedWrite()) {
            m_writtenBySuspendable.insert(nodep->varScopep());
        }
    }
    void visit(AstNodeCCall* const nodep) override {
        iterateChildren(nodep);
        if (!m_inProcess) return;
        // Keep a shared dispatch root instead of copying the full target family into
        // every caller. Children still run first to collect argument side effects.
        if (AstCFunc* const funcp = nodep->funcp()) {
            visitCalledCFunc(funcp, m_callTree.isDynamicCall(nodep));
        }
    }
    void visit(AstCFunc* const nodep) override {
        const auto& value = m_cfuncsCache(nodep);
        // Check whether it was already visited by visitCalledCFunc()
        if (value[0].m_state != CFuncCache::UNINITIALIZED
            || value[1].m_state != CFuncCache::UNINITIALIZED) {
            return;
        }
        iterateChildren(nodep);
    }
    void visit(AstExprStmt* nodep) override { iterateChildren(nodep); }

    //--------------------
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit AwaitVisitor(AstNetlist* nodep, LogicByScope& lbs, AstNodeStmt*& postUpdatesr,
                          TimingKit::Domains& externalDomains)
        : m_scopeTopp{nodep->topScopep()->scopep()}
        , m_lbs{lbs}
        , m_postUpdatesr{postUpdatesr}
        , m_externalDomains{externalDomains} {
        iterate(nodep);
    }
    ~AwaitVisitor() override {
        V3Stats::addStat("Scheduling, timing dense writer entries", m_writerEntries.size());
        V3Stats::addStat("Scheduling, timing dense writer visits", m_denseWriterVisits);
        V3Stats::addStat("Scheduling, timing dense process effects", m_denseProcessEffects);
        V3Stats::addStat("Scheduling, timing dense process unions", m_processEpoch);
        V3Stats::addStat("Scheduling, count of non-inlined signal writes in suspendables",
                         m_notInlinedWritesInSuspendableUsage);
        V3Stats::addStat("Scheduling, timing cached direct function bodies",
                         m_cachedFunctionBodies);
        V3Stats::addStat("Scheduling, timing direct call graph edges", m_cachedCallEdges);
        V3Stats::addStat("Scheduling, timing shared dispatch nodes", m_cachedDispatchNodes);
        V3Stats::addStat("Scheduling, timing stored domain pointers", m_storedDomainPointers);
        V3Stats::addStat("Scheduling, timing domain group memberships", m_domainGroupMemberships);
    }
};

TimingKit prepareTiming(AstNetlist* const netlistp) {
    if (!v3Global.usesTiming()) return {};
    LogicByScope lbs;
    AstNodeStmt* postUpdates = nullptr;
    TimingKit::Domains externalDomains;
    { AwaitVisitor{netlistp, lbs, postUpdates, externalDomains}; }
    return {std::move(lbs), postUpdates, std::move(externalDomains)};
}

//============================================================================
// Visits all forks and transforms their sub-statements into separate functions.

// Transform all forked processes into functions
class TransformForksVisitor final : public VNVisitor {
    // NODE STATE
    //  AstVar::user1()  -> bool.  Set true if the variable was declared before the current fork.
    const VNUser1InUse m_inuser1;

    // STATE
    bool m_inClass = false;  // Are we in a class?
    bool m_beginHasAwaits = false;  // Does the current begin have awaits?
    AstFork* m_forkp = nullptr;  // Current fork
    AstCFunc* m_funcp = nullptr;  // Current function

    // METHODS
    // Remap local vars referenced by the given fork function
    // TODO: We should only pass variables to the fork that are
    // live in the fork body, but for that we need a proper data
    // flow analysis framework which we don't have at the moment
    void remapLocals(AstCFunc* const funcp, AstCCall* const callp) {
        const VNUser2InUse user2InUse;  // AstVarScope -> AstVarScope: var to remap to
        funcp->foreach([&](AstNodeVarRef* refp) {
            AstVar* const varp = refp->varp();
            AstBasicDType* const dtypep = varp->dtypep()->basicp();
            // If not a fork..join, copy. All write refs should've been handled by V3Fork
            bool passByValue = !m_forkp->joinType().join();
            if (!varp->isFuncLocal()) {
                // Not func local. Its lifetime is longer than the forked process. Skip
                return;
            } else if (!varp->user1()) {
                // Not declared before the fork. It cannot outlive the forked process
                return;
            } else if (dtypep && dtypep->isForkSync()) {
                // We can just pass it by value to the new function
                passByValue = true;
            }
            // Remap the reference
            AstVarScope* const vscp = refp->varScopep();
            if (!vscp->user2p()) {
                // Clone the var to the new function
                AstVar* const newvarp
                    = new AstVar{varp->fileline(), VVarType::BLOCKTEMP, varp->name(), varp};
                newvarp->funcLocal(true);
                // A joined branch shares its caller's locals, including const ref
                // arguments.  Retain constness when forwarding one of those arguments
                // into the extracted coroutine; a writable ref cannot bind to it.
                newvarp->direction(passByValue          ? VDirection::INPUT
                                   : varp->isConstRef() ? VDirection::CONSTREF
                                                        : VDirection::REF);
                funcp->addArgsp(newvarp);
                AstVarScope* const newvscp
                    = new AstVarScope{newvarp->fileline(), funcp->scopep(), newvarp};
                funcp->scopep()->addVarsp(newvscp);
                vscp->user2p(newvscp);
                callp->addArgsp(new AstVarRef{
                    refp->fileline(), vscp,
                    (passByValue || varp->isConstRef()) ? VAccess::READ : VAccess::READWRITE});
            }
            AstVarScope* const newvscp = VN_AS(vscp->user2p(), VarScope);
            refp->varScopep(newvscp);
            refp->varp(newvscp->varp());
        });
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_inClass);
        m_inClass = VN_IS(nodep, Class);
        iterateChildren(nodep);
    }
    void visit(AstCFunc* nodep) override {
        VL_RESTORER(m_funcp);
        m_funcp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstVar* nodep) override {
        if (!m_forkp) nodep->user1(true);
    }
    void visit(AstFork* nodep) override {
        if (m_forkp) return;  // Handle forks in forks after moving them to new functions
        VL_RESTORER(m_forkp);
        m_forkp = nodep;
        iterateChildrenConst(nodep);  // Const, so we don't iterate the calls twice
        // Replace self with the function calls (no co_await, as we don't want the main
        // process to suspend whenever any of the children do)
        // V3Dead could have removed all statements from the fork, so guard against it
        // Inline begins now that they are not needed
        AstNode* resp = nullptr;
        if (AstNode* const declsp = nodep->declsp()) {
            resp = AstNode::addNext(resp, declsp->unlinkFrBackWithNext());
        }
        if (AstNode* const stmtsp = nodep->stmtsp()) {
            resp = AstNode::addNext(resp, stmtsp->unlinkFrBackWithNext());
        }
        while (AstBegin* const beginp = nodep->forksp()) {
            if (AstNode* const declsp = beginp->declsp()) {
                resp = AstNode::addNext(resp, declsp->unlinkFrBackWithNext());
            }
            if (AstNode* const stmtsp = beginp->stmtsp()) {
                resp = AstNode::addNext(resp, stmtsp->unlinkFrBackWithNext());
            }
            VL_DO_DANGLING(pushDeletep(beginp->unlinkFrBack()), beginp);
        }
        if (resp) {
            nodep->replaceWith(resp);
        } else {
            nodep->unlinkFrBack();
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstBegin* nodep) override {
        UASSERT_OBJ(m_forkp, nodep, "Begin outside of a fork");
        // Start with children, so later we only find awaits that are actually in this begin
        m_beginHasAwaits = false;
        iterateChildrenConst(nodep);
        if (!nodep->stmtsp()) return;
        if (!m_beginHasAwaits && !nodep->needProcess()) return;

        UASSERT_OBJ(!nodep->name().empty(), nodep, "Begin needs a name");
        // Create a function to put this begin's statements in
        FileLine* const flp = nodep->fileline();
        AstCFunc* const newfuncp = new AstCFunc{flp, m_funcp->name() + "__" + nodep->name(),
                                                m_funcp->scopep(), "VlCoroutine"};

        m_funcp->addNextHere(newfuncp);
        newfuncp->isLoose(m_funcp->isLoose());
        newfuncp->slow(m_funcp->slow());
        newfuncp->isConst(m_funcp->isConst());
        // A public parent can be inlined into a free evaluation function. Its
        // extracted branch must remain callable from that function too.
        newfuncp->declPrivate(m_funcp->declPrivate());
        // Create the call to the function
        AstCCall* const callp = new AstCCall{flp, newfuncp};
        callp->dtypeSetVoid();
        // If we're in a class, add a vlSymsp arg
        if (m_inClass) {
            newfuncp->addStmtsp(new AstCStmt{flp, "VL_KEEP_THIS;"});
            newfuncp->argTypes(EmitCUtil::symClassVar());
            callp->argTypes("vlSymsp");
        }
        // Put the begin's statements in the function
        if (AstNode* const declsp = nodep->declsp()) {
            newfuncp->addStmtsp(declsp->unlinkFrBackWithNext());
        }
        if (AstNode* const stmtsp = nodep->stmtsp()) {
            newfuncp->addStmtsp(stmtsp->unlinkFrBackWithNext());
        }
        // Replace the body of the begin with a call to the newly created function
        nodep->addStmtsp(callp->makeStmt());
        // Propagate if needs process
        if (nodep->needProcess()) {
            newfuncp->setNeedProcess();
            newfuncp->addStmtsp(new AstCStmt{flp, "vlProcess->finish();"});
        }
        remapLocals(newfuncp, callp);
    }
    void visit(AstCAwait* nodep) override {
        m_beginHasAwaits = true;
        iterateChildrenConst(nodep);
    }

    //--------------------
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit TransformForksVisitor(AstNetlist* nodep) { iterate(nodep); }
    ~TransformForksVisitor() override = default;
};

void transformForks(AstNetlist* const netlistp) {
    if (!v3Global.usesTiming()) return;
    { TransformForksVisitor{netlistp}; }
    V3Global::dumpCheckGlobalTree("transform_forks", 0, dumpTreeEitherLevel() >= 3);
}

}  // namespace V3Sched
