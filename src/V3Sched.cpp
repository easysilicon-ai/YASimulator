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
// V3Sched::schedule is the top level entry-point to the scheduling algorithm
// at a high level, the process is:
//
//  - Gather and classify all logic in the design based on what triggers its execution
//  - Schedule static, initial and final logic classes in source order
//  - Break combinational cycles by introducing hybrid logic
//  - Create 'settle' region that restores the combinational invariant
//  - Partition the clocked and combinational (including hybrid) logic into pre/act/nba.
//    All clocks (signals referenced in an AstSenTree) generated via a blocking assignment
//    (including combinationally generated signals) are computed within the act region.
//  - Replicate combinational logic
//  - Create input combinational logic loop
//  - Create the pre/act/nba triggers
//  - Create the 'act' region evaluation function
//  - Create the 'nba' region evaluation function
//  - Bolt it all together to create the '_eval' function
//
// Details of the algorithm are described in the internals documentation docs/internals.rst
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Sched.h"

#include "V3Const.h"
#include "V3EmitCBase.h"
#include "V3EmitV.h"
#include "V3Order.h"
#include "V3Os.h"
#include "V3SenExprBuilder.h"
#include "V3Stats.h"
#include "V3UniqueNames.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {

namespace {

//============================================================================
// Utility functions

std::vector<const AstSenTree*> getSenTreesUsedBy(const std::vector<const LogicByScope*>& lbsps) {
    const VNUser1InUse user1InUse;
    std::vector<const AstSenTree*> result;
    for (const LogicByScope* const lbsp : lbsps) {
        for (const auto& pair : *lbsp) {
            AstActive* const activep = pair.second;
            AstSenTree* const senTreep = activep->sentreep();
            if (senTreep->user1SetOnce()) continue;
            if (senTreep->hasClocked() || senTreep->hasHybrid()) result.push_back(senTreep);
        }
    }
    return result;
}

TriggerKit::SenItemSchedulerMap
getTimingOnlySchedulers(const std::vector<const AstSenTree*>& staticTreeps,
                        const LogicByScope& timingLbs) {
    std::unordered_set<VNRef<const AstSenItem>> staticItems;
    for (const AstSenTree* const senTreep : staticTreeps) {
        for (const AstSenItem* senItemp = senTreep->sensesp(); senItemp;
             senItemp = VN_AS(senItemp->nextp(), SenItem)) {
            staticItems.emplace(*senItemp);
        }
    }

    TriggerKit::SenItemSchedulerMap result;
    for (const auto& pair : timingLbs) {
        AstActive* const activep = pair.second;
        AstCMethodHard* const resumep
            = VN_AS(VN_AS(activep->stmtsp(), StmtExpr)->exprp(), CMethodHard);
        AstVarScope* const schedulerp = VN_AS(resumep->fromp(), VarRef)->varScopep();
        if (!schedulerp->dtypep()->basicp()->isTriggerScheduler()) continue;
        for (const AstSenItem* senItemp = activep->sentreep()->sensesp(); senItemp;
             senItemp = VN_AS(senItemp->nextp(), SenItem)) {
            if (staticItems.count(*senItemp)) continue;
            std::vector<AstVarScope*>& schedulers = result[*senItemp];
            if (std::find(schedulers.begin(), schedulers.end(), schedulerp) == schedulers.end()) {
                schedulers.push_back(schedulerp);
            }
        }
    }
    return result;
}

void remapSensitivities(const LogicByScope& lbs,
                        const std::unordered_map<const AstSenTree*, AstSenTree*>& senTreeMap) {
    for (const auto& pair : lbs) {
        AstActive* const activep = pair.second;
        AstSenTree* const senTreep = activep->sentreep();
        if (senTreep->hasCombo()) continue;
        activep->sentreep(senTreeMap.at(senTreep));
    }
}

void invertAndMergeSenTreeMap(
    V3Order::TrigToSenMap& result,
    const std::unordered_map<const AstSenTree*, AstSenTree*>& senTreeMap) {
    for (const auto& pair : senTreeMap) result.emplace(pair.second, pair.first);
}

// Physical interface members have value-change triggers. A VIF variable itself
// contains a binding; ordinary variable edges retain binding changes, while
// explicit member-read edges carry payload changes through addIfaceMemberDomains.
// Adding every payload trigger to a binding read makes unrelated members wake it.
std::vector<AstSenTree*> findTriggeredIface(const AstVarScope* const vscp,
                                            const VirtIfaceTriggers::VscpSensMap& vscpToSens) {
    std::vector<AstSenTree*> result;
    const auto it = vscpToSens.find(vscp);
    if (it != vscpToSens.end()) result.push_back(it->second);
    return result;
}

using IfaceMemberDomains
    = std::map<V3Order::VirtIfaceMember, std::vector<AstSenTree*>, V3Order::VirtIfaceMemberLess>;

IfaceMemberDomains makeIfaceMemberDomains(const VirtIfaceTriggers::VscpSensMap& sensitivities,
                                          const VirtIfaceTriggers& triggers) {
    IfaceMemberDomains result;
    for (const auto& entry : triggers.m_triggers) {
        const auto it = sensitivities.find(entry.m_vscp);
        if (it != sensitivities.end())
            result[{entry.m_ifacep, entry.m_memberp->name()}].push_back(it->second);
    }
    return result;
}

void addIfaceMemberDomains(const V3Order::VirtIfaceMemberReads& reads,
                           const IfaceMemberDomains& domains, std::vector<AstSenTree*>& out) {
    for (const auto& read : reads) {
        const auto it = domains.find(read);
        if (it != domains.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    }
}

// Value comparisons cover contents only when no referenced mutable object is hidden.
class ValueChangeCoverage final {
    std::unordered_map<const AstNodeDType*, bool> m_types;

public:
    bool covers(const AstNodeDType* dtypep) {
        dtypep = dtypep->skipRefp();
        if (!m_types.emplace(dtypep, false).second) return m_types.at(dtypep);
        bool covered = false;
        if (const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType)) {
            covered = basicp->keyword().isIntNumeric() || basicp->isDouble() || basicp->isString();
        } else if (VN_IS(dtypep, NodeArrayDType) || VN_IS(dtypep, DynArrayDType)
                   || VN_IS(dtypep, QueueDType)) {
            covered = covers(dtypep->subDTypep());
        } else if (const AstNodeUOrStructDType* const structp
                   = VN_CAST(dtypep, NodeUOrStructDType)) {
            covered = true;
            for (const AstMemberDType* memberp = structp->membersp(); memberp;
                 memberp = VN_AS(memberp->nextp(), MemberDType)) {
                if (!covers(memberp->subDTypep())) {
                    covered = false;
                    break;
                }
            }
        }
        // Recursive aggregates and class/interface/event/opaque handles retain all effects.
        m_types[dtypep] = covered;
        return covered;
    }
};

// Bound comparison/copy cost while observing concrete coroutine-written module state.
std::vector<AstVarScope*>
findCoroutineModuleValues(const std::vector<const LogicByScope*>& lbsps,
                          ValueChangeCoverage& coverage,
                          const std::set<const AstVarScope*>& alreadyCovered) {
    static constexpr int kMaxValueBits = 128;
    std::vector<AstVarScope*> result;
    std::unordered_set<const AstVarScope*> seen;
    for (const LogicByScope* const lbsp : lbsps) {
        for (const auto& pair : *lbsp) {
            const AstSenTree* const sentreep = pair.second->sentreep();
            if (!sentreep->hasCombo() && !sentreep->hasHybrid()) continue;
            pair.second->foreach([&](AstNodeVarRef* const refp) {
                if (!refp->access().isReadOrRW()) return;
                AstVarScope* const vscp = refp->varScopep();
                AstVar* const varp = vscp->varp();
                if (!varp->isWrittenBySuspendable() || varp->isFuncLocal()
                    || !VN_IS(vscp->scopep()->modp(), Module) || alreadyCovered.count(vscp))
                    return;
                const AstNodeDType* const dtypep = vscp->dtypep()->skipRefp();
                const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType);
                const bool isReal = basicp && basicp->isDouble();
                if (VN_IS(dtypep, UnpackArrayDType) || VN_IS(dtypep, DynArrayDType)
                    || VN_IS(dtypep, QueueDType) || (!dtypep->isIntegralOrPacked() && !isReal)
                    || dtypep->width() > kMaxValueBits || !coverage.covers(dtypep))
                    return;
                // Lookup-only deduplication preserves first AST encounter order in output.
                if (seen.emplace(vscp).second) result.push_back(vscp);
            });
        }
    }
    return result;
}

std::map<const AstVarScope*, AstSenTree*>
makeCoroutineValueDomains(const std::vector<AstVarScope*>& vscps, const TriggerKit& trigKit,
                          uint32_t firstIndex, AstVarScope* const trigVscp) {
    std::map<const AstVarScope*, AstSenTree*> result;
    for (size_t index = 0; index < vscps.size(); ++index) {
        result.emplace(vscps[index], trigKit.newExtraTriggerSenTree(
                                         trigVscp, firstIndex + static_cast<uint32_t>(index)));
    }
    return result;
}

//============================================================================
// Eval loop builder

struct EvalLoop final {
    // Flag set to true on entry to the first iteration of the loop
    AstVarScope* firstIterp;
    // The loop itself and statements around it
    AstNodeStmt* stmtsp;
};

// Create an eval loop with all the trimmings.
EvalLoop createEvalLoop(
    AstNetlist* netlistp,  //
    const std::string& tag,  // Tag for current phase
    const string& name,  // Name of current phase
    bool slow,  // Should create slow functions
    const TriggerKit& trigKit,  // The trigger kit
    AstVarScope* trigp,  // The trigger vector - may be nullptr if no triggers or using 'condp'
    AstNodeExpr* condp,  // Explicit condition that must be true to run 'phaseWorkp'
    AstNodeStmt* innerp,  // The inner loop, if any
    AstNodeStmt* phasePrepp,  // Prep statements run before checking triggers
    AstNodeStmt* phaseWorkp,  // The work to do if anything triggered
    // Extra statements to run after the work, even if no triggers fired. This function is
    // passed a variable, which must be set to true if we must continue and loop again,
    // and must be unmodified otherwise.
    std::function<AstNodeStmt*(AstVarScope*)> phaseExtra = [](AstVarScope*) { return nullptr; }  //
) {
    UASSERT(!trigp || !condp, "Cannot use both 'trigp' and 'condp' in 'createEvalLoop'");

    // All work is under a trigger or condition, so if there are none,
    // there is nothing to do besides executing the inner loop.
    if (!trigp && !condp) return {nullptr, innerp};

    const std::string varPrefix = "__V" + tag;
    AstScope* const scopeTopp = netlistp->topScopep()->scopep();
    FileLine* const flp = netlistp->fileline();

    // We wrap the prep/cond/work in a function for readability
    AstCFunc* const phaseFuncp = util::makeTopFunction(netlistp, "_eval_phase__" + tag, slow);
    {
        // Add the preparatory statements
        phaseFuncp->addStmtsp(phasePrepp);

        // The execute flag
        AstVarScope* const executeFlagp = scopeTopp->createTemp(varPrefix + "Execute", 1);
        executeFlagp->varp()->noReset(true);

        // If there is work in this phase, execute it if any triggers fired
        if (phaseWorkp) {
            AstNodeExpr* const lhsp = new AstVarRef{flp, executeFlagp, VAccess::WRITE};
            // If using explicit condition, that directly determines whether to execute,
            // otherwise check if any triggers are fired
            AstNodeExpr* const triggerp = condp ? condp : trigKit.newAnySetCall(trigp);
            phaseFuncp->addStmtsp(new AstAssign{flp, lhsp, triggerp});

            // Add the work
            AstIf* const ifp = new AstIf{flp, new AstVarRef{flp, executeFlagp, VAccess::READ}};
            ifp->addThensp(phaseWorkp);
            phaseFuncp->addStmtsp(ifp);
        }

        // Construct the extra statements
        AstNodeStmt* const extraWorkp = phaseExtra(executeFlagp);
        if (extraWorkp) phaseFuncp->addStmtsp(extraWorkp);

        // The function returns ture iff it did run work
        phaseFuncp->rtnType("bool");
        AstNodeExpr* const retp
            = phaseWorkp || extraWorkp
                  ? static_cast<AstNodeExpr*>(new AstVarRef{flp, executeFlagp, VAccess::READ})
                  : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitFalse{}});
        phaseFuncp->addStmtsp(new AstCReturn{flp, retp});
    }

    // The result statements
    AstNodeStmt* stmtps = nullptr;

    // Prof-exec section push
    if (v3Global.opt.profExec()) {  //
        stmtps = AstCStmt::profExecSectionPush(flp, "loop " + tag);
    }

    const auto addVar = [&](const std::string& name, int width, uint32_t initVal, bool init) {
        const string tempName{"__V" + tag + name};
        AstVarScope* const vscp = tempName == "__VstlFirstIteration"
                                      ? netlistp->stlFirstIterationp()
                                      : scopeTopp->createTemp(tempName, width);
        vscp->varp()->noReset(true);
        vscp->varp()->isInternal(true);
        if (init) stmtps = AstNode::addNext(stmtps, util::setVar(vscp, initVal));
        return vscp;
    };

    // The iteration counter
    AstVarScope* const counterp = addVar("IterCount", 32, 0, true);
    // The first iteration flag - cleared in 'phasePrepp' if used
    AstVarScope* const firstIterFlagp = addVar("FirstIteration", 1, 1, true);
    // Phase function result
    AstVarScope* const phaseResultp = addVar("PhaseResult", 1, 0, false);

    // The loop
    {
        AstLoop* const loopp = new AstLoop{flp};
        stmtps->addNext(loopp);

        // Check the iteration limit (aborts if exceeded). Dump triggers if using triggers.
        AstNodeStmt* dumpCallp = trigp ? trigKit.newDumpCall(trigp, tag, false) : nullptr;
        loopp->addStmtsp(util::checkIterationLimit(netlistp, name, counterp, dumpCallp));
        // Increment the iteration counter
        loopp->addStmtsp(util::incrementVar(counterp));

        // Execute the inner loop
        loopp->addStmtsp(innerp);

        // Call the phase function to execute the current work. If we did
        // work, then need to loop again, so set the continuation flag.
        // If used, the first iteration flag is cleared when consumed, no
        // need to reset it
        AstCCall* const callp = new AstCCall{flp, phaseFuncp};
        callp->dtypeSetBit();
        AstAssign* const resultAssignp
            = new AstAssign{flp, new AstVarRef{flp, phaseResultp, VAccess::WRITE}, callp};
        loopp->addStmtsp(resultAssignp);
        // Clear FirstIteration flag
        AstAssign* const firstClearp
            = new AstAssign{flp, new AstVarRef{flp, firstIterFlagp, VAccess::WRITE},
                            new AstConst{flp, AstConst::BitFalse()}};
        loopp->addStmtsp(firstClearp);
        // Continues until the continuation flag is clear
        loopp->addStmtsp(
            new AstLoopTest{flp, loopp, new AstVarRef{flp, phaseResultp, VAccess::READ}});
    }

    // Prof-exec section pop
    if (v3Global.opt.profExec()) {
        stmtps->addNext(AstCStmt::profExecSectionPop(flp, "loop " + tag));
    }

    return {firstIterFlagp, stmtps};
}

//============================================================================
// Collect and classify all logic in the design

enum class InitialRegion : uint8_t { ACTIVE, ARM, REACTIVE };

InitialRegion initialRegion(const AstNode* nodep) {
    if (const AstAlways* const alwaysp = VN_CAST(nodep, Always)) {
        if (alwaysp->timingInitialArm()) return InitialRegion::ARM;
    }
    if (const AstNodeProcedure* const procp = VN_CAST(nodep, NodeProcedure)) {
        if (procp->reactive()) return InitialRegion::REACTIVE;
    }
    return InitialRegion::ACTIVE;
}

// V3Active may collect multiple time-zero processes under one AstActive. Split mixed-region
// lists before classification so pre-arming an implicit always never moves an unrelated initial
// block ahead of the X-transition snapshot.
void splitInitialActives(AstNetlist* netlistp) {
    std::vector<std::pair<AstScope*, AstActive*>> candidates;
    netlistp->foreach([&](AstScope* scopep) {
        scopep->foreach([&](AstActive* activep) {
            if (activep->sentreep()->hasInitial()) candidates.emplace_back(scopep, activep);
        });
    });

    for (const auto& pair : candidates) {
        AstScope* const scopep = pair.first;
        AstActive* const activep = pair.second;
        uint8_t regions = 0;
        for (AstNode* nodep = activep->stmtsp(); nodep; nodep = nodep->nextp()) {
            regions |= static_cast<uint8_t>(1U << static_cast<uint8_t>(initialRegion(nodep)));
        }
        if (!(regions & (regions - 1U))) continue;

        AstActive* activeRegionp = nullptr;
        AstActive* armRegionp = nullptr;
        AstActive* reactiveRegionp = nullptr;
        for (AstNode *nodep = activep->stmtsp(), *nextp; nodep; nodep = nextp) {
            nextp = nodep->nextp();
            nodep->unlinkFrBack();
            AstActive** targetpp = nullptr;
            switch (initialRegion(nodep)) {
            case InitialRegion::ACTIVE: targetpp = &activeRegionp; break;
            case InitialRegion::ARM: targetpp = &armRegionp; break;
            case InitialRegion::REACTIVE: targetpp = &reactiveRegionp; break;
            }
            if (!*targetpp) {
                *targetpp
                    = new AstActive{activep->fileline(), activep->name(), activep->sentreep()};
                scopep->addBlocksp(*targetpp);
            }
            (*targetpp)->addStmtsp(nodep);
        }
        activep->unlinkFrBack();
        VL_DO_DANGLING(activep->deleteTree(), activep);
    }
}

LogicClasses gatherLogicClasses(AstNetlist* netlistp) {
    LogicClasses result;

    splitInitialActives(netlistp);

    netlistp->foreach([&](AstScope* scopep) {
        scopep->foreach([&](AstActive* activep) {
            AstSenTree* const senTreep = activep->sentreep();
            if (senTreep->hasStatic()) {
                UASSERT_OBJ(!senTreep->sensesp()->nextp(), activep,
                            "static initializer with additional sensitivities");
                result.m_static.emplace_back(scopep, activep);
            } else if (senTreep->hasInitial()) {
                UASSERT_OBJ(!senTreep->sensesp()->nextp(), activep,
                            "'initial' logic with additional sensitivities");
                if (const AstAlways* const alwaysp = VN_CAST(activep->stmtsp(), Always)) {
                    if (alwaysp->timingInitialArm()) {
                        result.m_initialArm.emplace_back(scopep, activep);
                    } else if (alwaysp->reactive()) {
                        result.m_initialReactive.emplace_back(scopep, activep);
                    } else {
                        result.m_initial.emplace_back(scopep, activep);
                    }
                } else if (const AstNodeProcedure* const procp
                           = VN_CAST(activep->stmtsp(), NodeProcedure)) {
                    if (procp->reactive()) {
                        result.m_initialReactive.emplace_back(scopep, activep);
                    } else {
                        result.m_initial.emplace_back(scopep, activep);
                    }
                } else {
                    result.m_initial.emplace_back(scopep, activep);
                }
            } else if (senTreep->hasFinal()) {
                UASSERT_OBJ(!senTreep->sensesp()->nextp(), activep,
                            "'final' logic with additional sensitivities");
                result.m_final.emplace_back(scopep, activep);
            } else if (senTreep->hasCombo()) {
                UASSERT_OBJ(!senTreep->sensesp()->nextp(), activep,
                            "combinational logic with additional sensitivities");
                if (VN_IS(activep->stmtsp(), AlwaysPostponed)) {
                    result.m_postponed.emplace_back(scopep, activep);
                } else {
                    result.m_comb.emplace_back(scopep, activep);
                }
            } else {
                UASSERT_OBJ(senTreep->hasClocked(), activep, "What else could it be?");
                if (VN_IS(activep->stmtsp(), AlwaysObserved)) {
                    result.m_observed.emplace_back(scopep, activep);
                } else if (VN_IS(activep->stmtsp(), AlwaysReactive)) {
                    result.m_reactive.emplace_back(scopep, activep);
                } else {
                    result.m_clocked.emplace_back(scopep, activep);
                }
            }
        });
    });

    return result;
}

//============================================================================
// Simple ordering in source order

void orderSequentially(AstCFunc* funcp, const LogicByScope& lbs) {
    // Create new subfunc for scope
    const auto createNewSubFuncp = [&](AstScope* const scopep) {
        const string subName{funcp->name() + "__" + scopep->nameDotless()};
        AstCFunc* const subFuncp = new AstCFunc{scopep->fileline(), subName, scopep};
        subFuncp->isLoose(true);
        subFuncp->isConst(false);
        subFuncp->declPrivate(true);
        subFuncp->slow(funcp->slow());
        scopep->addBlocksp(subFuncp);
        // Call it from the top function
        funcp->addStmtsp(util::callVoidFunc(subFuncp));
        return subFuncp;
    };
    const VNUser1InUse user1InUse;  // AstScope -> AstCFunc: the sub-function for the scope
    const VNUser2InUse user2InUse;  // AstScope -> int: sub-function counter used for names
    for (const auto& pair : lbs) {
        AstScope* const scopep = pair.first;
        AstActive* const activep = pair.second;
        // Create a sub-function per scope so we can V3Combine them later
        if (!scopep->user1p()) scopep->user1p(createNewSubFuncp(scopep));
        // Add statements to sub-function
        for (AstNode *logicp = activep->stmtsp(), *nextp; logicp; logicp = nextp) {
            auto* subFuncp = VN_AS(scopep->user1p(), CFunc);
            nextp = logicp->nextp();
            if (AstNodeProcedure* const procp = VN_CAST(logicp, NodeProcedure)) {
                if (AstNode* bodyp = procp->stmtsp()) {
                    bodyp->unlinkFrBackWithNext();
                    // If the process is suspendable, we need a separate function (a coroutine)
                    if (procp->isSuspendable()) {
                        funcp->slow(false);
                        subFuncp = createNewSubFuncp(scopep);
                        subFuncp->name(subFuncp->name() + "__Vtiming__"
                                       + cvtToStr(scopep->user2Inc()));
                        subFuncp->rtnType("VlCoroutine");
                        if (VN_IS(procp, Always)) {
                            subFuncp->slow(false);
                            FileLine* const flp = procp->fileline();
                            AstNodeExpr* const condp = new AstCExpr{
                                flp, "VL_LIKELY(!vlSymsp->_vm_contextp__->gotFinish())", 1};
                            AstLoop* const loopp = new AstLoop{flp};
                            loopp->addStmtsp(new AstLoopTest{flp, loopp, condp});
                            loopp->addStmtsp(bodyp);
                            bodyp = loopp;
                        }
                    }
                    subFuncp->addStmtsp(bodyp);
                    if (procp->needProcess()) subFuncp->setNeedProcess();
                    util::splitCheck(subFuncp);
                }
            } else {
                logicp->unlinkFrBack();
                subFuncp->addStmtsp(logicp);
            }
        }
        if (activep->backp()) activep->unlinkFrBack();
        VL_DO_DANGLING(activep->deleteTree(), activep);
    }
}

//============================================================================
// Create simply ordered functions

AstCFunc* createStatic(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_static", /* slow: */ true);

    const LogicByScope& orig = logicClasses.m_static;
    if (orig.size() <= 1) {
        orderSequentially(funcp, orig);
        return funcp;
    }

    // Level-based module sorting can reorder packages so that an importing
    // package runs before the imported one.  Re-sort package entries by source
    // file position to restore compilation order (IEEE 1800-2023 26.3).
    std::vector<size_t> indices(orig.size());
    for (size_t i = 0; i < orig.size(); ++i) indices[i] = i;
    std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        const AstNodeModule* const modA = orig[a].first->modp();
        const AstNodeModule* const modB = orig[b].first->modp();
        const bool isPkgA = VN_IS(modA, Package);
        const bool isPkgB = VN_IS(modB, Package);
        if (isPkgA != isPkgB) return isPkgA;  // Packages before non-packages
        if (isPkgA && isPkgB) {
            // Sort packages by source file position (compilation order)
            return modA->fileline()->operatorCompare(*modB->fileline()) < 0;
        }
        return false;  // Both non-package: preserve original order
    });
    LogicByScope sorted;
    sorted.reserve(orig.size());
    for (const size_t i : indices) sorted.emplace_back(orig[i].first, orig[i].second);

    orderSequentially(funcp, sorted);
    return funcp;  // Not splitting yet as it is not final
}

AstCFunc* createInitialArm(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_initial_arm", /* slow: */ true);
    orderSequentially(funcp, logicClasses.m_initialArm);
    util::splitCheck(funcp);
    return funcp;
}

void createInitial(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_initial", /* slow: */ true);
    orderSequentially(funcp, logicClasses.m_initial);
    util::splitCheck(funcp);
}

AstCFunc* createInitialReactive(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    if (logicClasses.m_initialReactive.empty()) return nullptr;
    AstCFunc* const funcp
        = util::makeTopFunction(netlistp, "_eval_initial_reactive", /* slow: */ true);
    orderSequentially(funcp, logicClasses.m_initialReactive);
    util::splitCheck(funcp);
    return funcp;
}

AstCFunc* createPostponed(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    if (logicClasses.m_postponed.empty()) return nullptr;
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_postponed", /* slow: */ true);
    orderSequentially(funcp, logicClasses.m_postponed);
    util::splitCheck(funcp);
    return funcp;
}

void createFinal(AstNetlist* netlistp, const LogicClasses& logicClasses) {
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_final", /* slow: */ true);
    orderSequentially(funcp, logicClasses.m_final);
    util::splitCheck(funcp);
}

// Real dependency tracking observes representation: floating-point inequality
// never settles on NaN and cannot observe the sign bit of zero.
void normalizeRealValueTrigger(const TriggerKit& trigKit, AstVarScope* const vscp) {
    const AstBasicDType* const dtypep = VN_CAST(vscp->dtypep()->skipRefp(), BasicDType);
    if (!dtypep || !dtypep->isDouble()) return;
    AstAssign* const samplep = VN_AS(trigKit.compBasep()->stmtsp(), Assign);
    AstNodeBiop* const comparep = VN_AS(samplep->rhsp()->unlinkFrBack(), NodeBiop);
    AstNodeExpr* const lhsp = comparep->lhsp()->unlinkFrBack();
    AstNodeExpr* const rhsp = comparep->rhsp()->unlinkFrBack();
    FileLine* const flp = samplep->fileline();
    samplep->rhsp(new AstNeq{flp, new AstRealToBits{flp, lhsp}, new AstRealToBits{flp, rhsp}});
    VNDeleter deleter;
    deleter.pushDeletep(comparep);
}

// Index direct assignments once, without expanding the transitive call graph. A source that
// escapes through another write form retains ordinary sampling. Keep flags per source so
// independent NBA tasks do not acquire an artificial shared writer or a data race.
class ModuleValueWrites final : public VNVisitor {
    // The parser loads the compiler-owned standard package in a separate source buffer.
    // Its process wrappers touch process/RNG state, not unmodelled module storage.
    // Use buffer identity so inlined clones retain provenance, and user `line directives
    // cannot turn arbitrary user C into trusted standard-library code.
    const VFileContent* const m_stdContentp;
    std::unordered_map<const AstVarScope*, std::vector<AstNodeAssign*>> m_writers;
    std::unordered_set<const AstVarScope*> m_unsupported;
    std::unordered_map<const AstVarScope*, std::string> m_unsupportedWhy;  // First reason
    // Sources a method call is made on (such as an event's fire()); such a call can change
    // a value without an assignment
    std::unordered_set<const AstVarScope*> m_methodTargets;
    std::unordered_set<std::string> m_memberWriteNames;  // Members written through handles
    std::unordered_set<std::string> m_unknownIfaceNames;  // ... of an unknown interface
    size_t m_unattributedMemberWrites = 0;  // Handle writes to interfaces without sources
    std::unordered_set<const AstNodeAssign*> m_seen;
    // Interfaces are keyed by their original name: a parameterized interface has one
    // AstIface per specialization, and a handle's type may name another specialization
    // than the instance it addresses at run time.
    using IfaceMemberNames = std::unordered_map<std::string, std::unordered_set<std::string>>;
    using IfaceMember = std::pair<std::string, std::string>;
    IfaceMemberNames m_sourceNames;
    IfaceMemberNames m_indirectNames;
    // Interface member writes whose instance is chosen at run time, through a virtual
    // interface handle or by a method dispatched through one. Such a write can change the
    // member of every instance, so it marks every instance as possibly changed.
    std::map<IfaceMember, std::vector<AstNodeAssign*>> m_indirectWriters;
    std::set<std::pair<IfaceMember, const AstNodeAssign*>> m_seenIndirect;
    std::set<IfaceMember> m_indirectUnsupported;
    std::unordered_set<const AstCFunc*> m_vifCallables;  // Reachable through a VIF method call
    std::unordered_set<const AstNodeAssign*> m_conditionalWrites;
    // Call statements writing a source through a reference argument of a non-coroutine
    // function: the write completes when the call returns
    std::unordered_map<const AstVarScope*, std::vector<AstNodeStmt*>> m_callWriters;
    const bool m_trackIndirect;  // Track writes through virtual interfaces
    bool m_inCoroutine = false;
    bool m_inVifCallable = false;
    bool m_hasOpaqueWrites = false;
    // Statistics for why sources cannot be tracked
    size_t m_nonAssignWrites = 0;
    std::map<std::string, size_t> m_nonAssignKinds;  // Statement kinds of unsupported writes
    size_t m_indirectNonAssignWrites = 0;

    bool isStdPackageCall(const AstNode* const nodep) const {
        return m_stdContentp && nodep->fileline()->contentp() == m_stdContentp;
    }

    // The interface whose instances hold this source. Members created by earlier passes (such as
    // clocking block drive flags) are written through interface handles without sensIfacep().
    static const AstIface* ifaceOf(const AstVarScope* const sourcep) {
        if (const AstIface* const ifacep = sourcep->varp()->sensIfacep()) return ifacep;
        return VN_CAST(sourcep->scopep()->modp(), Iface);
    }

    static std::string ifaceKey(const AstIface* const ifacep) {
        return ifacep->origName().empty() ? ifacep->name() : ifacep->origName();
    }

    bool hasIndirectWriter(const AstVarScope* const sourcep) const {
        const AstVar* const varp = sourcep->varp();
        const AstIface* const ifacep = ifaceOf(sourcep);
        if (!ifacep) return false;
        const auto found = m_indirectNames.find(ifaceKey(ifacep));
        return found != m_indirectNames.end()
               && (found->second.count(varp->name()) || found->second.count(varp->origName()));
    }

    // Names under which an interface member source can be written indirectly
    std::vector<IfaceMember> indirectKeys(const AstVarScope* const sourcep) const {
        std::vector<IfaceMember> keys;
        const AstVar* const varp = sourcep->varp();
        const AstIface* const ifacep = ifaceOf(sourcep);
        if (!ifacep) return keys;
        keys.emplace_back(ifaceKey(ifacep), varp->name());
        if (!varp->origName().empty() && varp->origName() != varp->name()) {
            keys.emplace_back(ifaceKey(ifacep), varp->origName());
        }
        return keys;
    }

    // The node whose child list holds 'nodep'
    static AstNode* parentOf(AstNode* nodep) {
        while (nodep->backp() && nodep->backp()->nextp() == nodep) nodep = nodep->backp();
        return nodep->backp();
    }
    // A continuous assignment inside a statement list (as V3Dfg emits them, or after ordering)
    // writes when it executes, so a following statement observes the write. A continuous
    // assignment that is itself a logic block has no place for such a statement.
    static bool isStatementAssignW(AstNodeAssign* const assignp) {
        if (!VN_IS(assignp, AssignW) || assignp->timingControlp()) return false;
        const AstNode* const parentp = parentOf(assignp);
        return parentp && !VN_IS(parentp, Active) && !VN_IS(parentp, Scope)
               && !VN_IS(parentp, NodeModule);
    }
    // The assignment completing a write when 'nodep' is (part of) its target, else nullptr.
    // Forced assignments complete their write elsewhere. A non-blocking assignment still
    // present at scheduling is one in a task or function: V3Delayed lowered all others,
    // and V3Timing placed these after a wait for the NBA region in a forked process, so
    // they are emitted as, and execute as, immediate writes.
    static AstNodeAssign* lhsAssign(AstNode* const nodep) {
        AstNode* childp = nodep;
        while (AstNode* const abovep = childp->firstAbovep()) {
            if (AstNodeAssign* const assignp = VN_CAST(abovep, NodeAssign)) {
                if (assignp->lhsp() != childp) return nullptr;
                const bool immediateDly = VN_IS(assignp, AssignDly) && !assignp->timingControlp();
                if (!VN_IS(assignp, Assign) && !VN_IS(assignp, AssignCompound)
                    && !isStatementAssignW(assignp) && !immediateDly) {
                    return nullptr;
                }
                return assignp;
            }
            if (!VN_IS(abovep, NodeExpr)) return nullptr;
            childp = abovep;
        }
        return nullptr;
    }

    void addIndirectWrite(const AstIface* const ifacep, const AstVar* const varp,
                          AstNode* const writep) {
        // Every interface member name written through a handle: a never-written source
        // must not share one (see isNeverWritten)
        m_memberWriteNames.emplace(varp->name());
        if (!varp->origName().empty()) m_memberWriteNames.emplace(varp->origName());
        if (!ifacep) {
            // Interface not known: the write may target any source of this member name
            m_unknownIfaceNames.emplace(varp->name());
            if (!varp->origName().empty()) m_unknownIfaceNames.emplace(varp->origName());
            return;
        }
        const std::string ifaceName = ifaceKey(ifacep);
        IfaceMemberNames::const_iterator found = m_sourceNames.find(ifaceName);
        if (found == m_sourceNames.end()) {
            ++m_unattributedMemberWrites;  // No source in any specialization: irrelevant
            return;
        }
        std::vector<std::string> names;
        if (found->second.count(varp->name())) names.push_back(varp->name());
        if (!varp->origName().empty() && varp->origName() != varp->name()
            && found->second.count(varp->origName())) {
            names.push_back(varp->origName());
        }
        if (names.empty()) return;
        AstNodeAssign* const assignp = m_trackIndirect ? lhsAssign(writep) : nullptr;
        if (m_trackIndirect && !assignp) ++m_indirectNonAssignWrites;
        for (const std::string& name : names) {
            m_indirectNames[ifaceName].emplace(name);
            const IfaceMember key{ifaceName, name};
            if (!assignp) {
                m_indirectUnsupported.emplace(key);
            } else if (m_seenIndirect.emplace(key, assignp).second) {
                m_indirectWriters[key].push_back(assignp);
            }
        }
    }

    void collectVifCallables(AstNode* const rootp) {
        std::vector<AstCFunc*> worklist;
        rootp->foreach([&](AstCMethodCall* const callp) {
            const AstIfaceRefDType* const dtypep
                = VN_CAST(callp->fromp()->dtypep()->skipRefp(), IfaceRefDType);
            if (dtypep && dtypep->isVirtual() && m_vifCallables.emplace(callp->funcp()).second) {
                worklist.push_back(callp->funcp());
            }
        });
        while (!worklist.empty()) {
            AstCFunc* const funcp = worklist.back();
            worklist.pop_back();
            funcp->foreach([&](AstNodeCCall* const callp) {
                if (m_vifCallables.emplace(callp->funcp()).second) {
                    worklist.push_back(callp->funcp());
                }
            });
        }
    }

    void visit(AstCFunc* const funcp) override {
        VL_RESTORER(m_inCoroutine);
        VL_RESTORER(m_inVifCallable);
        m_inCoroutine = funcp->isCoroutine();
        m_inVifCallable = m_vifCallables.count(funcp);
        iterateChildren(funcp);
    }
    void visit(AstAlways* const nodep) override {
        VL_RESTORER(m_inCoroutine);
        m_inCoroutine = nodep->isSuspendable();
        iterateChildren(nodep);
    }
    void visit(AstAlwaysPost* const nodep) override {
        VL_RESTORER(m_inCoroutine);
        m_inCoroutine = false;
        iterateChildren(nodep);
    }
    void visit(AstNodeVarRef* const refp) override {
        if (!refp->access().isWriteOrRW()) return;
        const auto found = m_writers.find(refp->varScopep());
        if (found == m_writers.end()) return;
        // An assignment cannot write its own whole right-hand side. Clocking block output
        // initializers copy their write-marked drive expression there.
        if (const AstNodeAssign* const assignp = VN_CAST(refp->firstAbovep(), NodeAssign)) {
            if (m_trackIndirect && assignp->rhsp() == refp) return;
        }
        const AstVar* const varp = refp->varp();
        if (m_trackIndirect && m_inVifCallable
            && VN_IS(refp->varScopep()->scopep()->modp(), Iface)) {
            // A method dispatched through a VIF writes the instance it was called on.
            addIndirectWrite(ifaceOf(refp->varScopep()), varp, refp);
            return;
        }
        AstNodeAssign* assignp = nullptr;
        if (m_trackIndirect) {
            // A partial write (bit, element or member select) completes with its assignment.
            assignp = lhsAssign(refp);
        } else if (AstAssign* const directp = VN_CAST(refp->backp(), Assign)) {
            if (directp->lhsp() == refp) assignp = directp;
        }
        if (!assignp && m_trackIndirect) {
            if (AstNodeStmt* const callStmtp = callArgWriter(refp)) {
                std::vector<AstNodeStmt*>& stmts = m_callWriters[refp->varScopep()];
                if (std::find(stmts.begin(), stmts.end(), callStmtp) == stmts.end()) {
                    stmts.push_back(callStmtp);
                }
                return;
            }
        }
        if (!assignp) {
            ++m_nonAssignWrites;
            if (m_trackIndirect) {
                std::string path;
                AstNode* childp = refp;
                AstNode* stmtp = refp->firstAbovep();
                while (stmtp && VN_IS(stmtp, NodeExpr)) {
                    path += std::string{stmtp->typeName()} + "<";
                    childp = stmtp;
                    stmtp = stmtp->firstAbovep();
                }
                std::string where = stmtp ? stmtp->typeName() : "list";
                if (!stmtp) {
                    // Later in a list: name the actual parent for diagnostics
                    const AstNode* const parentp = childp->aboveLoopp();
                    where += std::string{"@"} + (parentp ? parentp->typeName() : "?");
                }
                if (const AstNodeAssign* const ap = VN_CAST(stmtp, NodeAssign)) {
                    where += ap->lhsp() == childp   ? "(lhs)"
                             : ap->rhsp() == childp ? "(rhs)"
                                                    : "(other)";
                }
                ++m_nonAssignKinds[path + where];
                m_unsupportedWhy.emplace(refp->varScopep(), path + where);
            }
            m_unsupported.emplace(refp->varScopep());
        } else {
            if (m_seen.emplace(assignp).second) found->second.push_back(assignp);
            if (m_inCoroutine) m_conditionalWrites.emplace(assignp);
        }
    }
    void visit(AstMemberSel* const memberp) override {
        // Numeric class properties have separate object storage. Only interface member
        // writes can address the concrete interface/module state sampled here.
        if (memberp->access().isWriteOrRW()) {
            if (const AstIfaceRefDType* const dtypep
                = VN_CAST(memberp->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
                // All instances of this interface may alias a VIF. An unrelated interface or
                // ordinary module with the same member name cannot be written through it.
                // The cell, when known (such as an interface instance nested in another
                // interface), names the actual interface; ifacep() alone may be absent.
                addIndirectWrite(dtypep->ifaceViaCellp(), memberp->varp(), memberp);
            }
        }
        iterateChildren(memberp);
    }
    void visit(AstCMethodHard* const nodep) override {
        nodep->fromp()->foreach([&](const AstNodeVarRef* const refp) {
            if (refp->varScopep() && m_writers.count(refp->varScopep())) {
                m_methodTargets.emplace(refp->varScopep());
            }
        });
        iterateChildren(nodep);
    }
    void visit(AstCMethodCall* const nodep) override {
        nodep->fromp()->foreach([&](const AstNodeVarRef* const refp) {
            if (refp->varScopep() && m_writers.count(refp->varScopep())) {
                m_methodTargets.emplace(refp->varScopep());
            }
        });
        iterateChildren(nodep);
    }
    void visit(AstCStmtUser* const nodep) override {
        if (!isStdPackageCall(nodep)) m_hasOpaqueWrites = true;
        iterateChildren(nodep);
    }
    void visit(AstSystemCSection* const nodep) override {
        // Constructor/destructor C is lowered only after scheduling. It can write
        // module storage without a corresponding SV assignment in this writer index.
        if (!isStdPackageCall(nodep)) m_hasOpaqueWrites = true;
    }
    void visit(AstCExprUser* const nodep) override {
        if (!nodep->isPure() && !isStdPackageCall(nodep)) m_hasOpaqueWrites = true;
        iterateChildren(nodep);
    }
    void visit(AstNode* const nodep) override { iterateChildren(nodep); }

public:
    ModuleValueWrites(const std::vector<AstVarScope*>& sources, const std::vector<AstNode*>& roots)
        : m_stdContentp{v3Global.rootp()->stdPackagep()
                            ? v3Global.rootp()->stdPackagep()->fileline()->contentp()
                            : nullptr}
        , m_trackIndirect{v3Global.opt.fTriggerDirty()} {
        for (AstVarScope* const sourcep : sources) {
            m_writers.emplace(sourcep, std::vector<AstNodeAssign*>{});
            const AstVar* const varp = sourcep->varp();
            if (const AstIface* const ifacep = ifaceOf(sourcep)) {
                std::unordered_set<std::string>& names = m_sourceNames[ifaceKey(ifacep)];
                names.emplace(varp->name());
                if (!varp->origName().empty()) names.emplace(varp->origName());
            }
            if (varp->isSigPublic() || varp->isPrimaryInish() || varp->isForced()
                || varp->isWrittenByDpi() || varp->isSc()) {
                m_unsupported.emplace(sourcep);
                m_unsupportedWhy.emplace(sourcep, varp->isForced()         ? "forced"
                                                  : varp->isSigPublic()    ? "public"
                                                  : varp->isWrittenByDpi() ? "dpi"
                                                                           : "port/sc");
            }
        }
        if (m_trackIndirect) {
            for (AstNode* const rootp : roots) collectVifCallables(rootp);
        }
        for (AstNode* const rootp : roots) iterate(rootp);
        size_t trackable = 0;
        size_t missing = 0;
        size_t indirect = 0;
        size_t indirectTracked = 0;
        size_t indirectBlocked = 0;
        size_t unsupported = 0;
        for (const auto& entry : m_writers) {
            const bool tracked = canTrack(entry.first);
            if (tracked) ++trackable;
            if (!hasWriters(entry.first)) ++missing;
            if (m_unsupported.count(entry.first)) ++unsupported;
            if (hasIndirectWriter(entry.first)) {
                ++indirect;
                if (tracked) ++indirectTracked;
                if (isIndirectBlocked(entry.first)) ++indirectBlocked;
            }
        }
        V3Stats::addStat("Scheduling, Module snapshot trackable sources", trackable);
        V3Stats::addStat("Scheduling, Module snapshot sources missing direct writers", missing);
        V3Stats::addStat("Scheduling, Module snapshot sources with interface writers", indirect);
        V3Stats::addStat("Scheduling, Module snapshot opaque write fallback", m_hasOpaqueWrites);
        V3Stats::addStat("Scheduling, Module snapshot interface writes without sources",
                         m_unattributedMemberWrites);
        if (m_trackIndirect) {
            V3Stats::addStat("Scheduling, Module snapshot interface-written sources tracked",
                             indirectTracked);
            V3Stats::addStat("Scheduling, Module snapshot interface-written sources blocked",
                             indirectBlocked);
            V3Stats::addStat("Scheduling, Module snapshot sources with unsupported writers",
                             unsupported);
            V3Stats::addStat("Scheduling, Module snapshot non-assignment writes",
                             m_nonAssignWrites);
            V3Stats::addStat("Scheduling, Module snapshot non-assignment interface writes",
                             m_indirectNonAssignWrites);
            V3Stats::addStat("Scheduling, Module snapshot VIF-dispatched callables",
                             m_vifCallables.size());
            for (const auto& entry : m_nonAssignKinds) {
                V3Stats::addStat("Scheduling, Module snapshot non-assignment writes in "
                                     + entry.first,
                                 entry.second);
            }
        }
    }

    bool isIndirectBlocked(const AstVarScope* const sourcep) const {
        for (const IfaceMember& key : indirectKeys(sourcep)) {
            if (m_indirectUnsupported.count(key)) return true;
        }
        return false;
    }

    // The statement calling a non-coroutine function with 'refp' as an argument, if any
    static AstNodeStmt* callArgWriter(const AstNodeVarRef* const refp) {
        AstCCall* const callp = VN_CAST(refp->aboveLoopp(), CCall);
        if (!callp || callp->funcp()->isCoroutine()) return nullptr;
        bool isArg = false;
        for (const AstNode* argp = callp->argsp(); argp; argp = argp->nextp()) {
            if (argp == refp) isArg = true;
        }
        if (!isArg) return nullptr;
        return VN_CAST(callp->backp(), StmtExpr);
    }
    bool hasWriters(const AstVarScope* const sourcep) const {
        const auto found = m_writers.find(sourcep);
        if (found != m_writers.end() && !found->second.empty()) return true;
        if (m_callWriters.count(sourcep)) return true;
        for (const IfaceMember& key : indirectKeys(sourcep)) {
            if (m_indirectWriters.count(key)) return true;
        }
        return false;
    }

    // A plain value with no write anywhere in the design (and none of the external writers
    // excluded above) keeps the value it had at initialization, before the first trigger
    // evaluation, which computes every word.  Events, handles and other values a method
    // call can change are excluded.
    bool isNeverWritten(const AstVarScope* const sourcep) const {
        if (m_methodTargets.count(sourcep) || hasMemberWriteName(sourcep, m_memberWriteNames)) {
            return false;
        }
        // Constants (such as constant pool lookup tables) are initialized before any trigger
        if (sourcep->varp()->isConst()) return true;
        const AstBasicDType* const basicp = VN_CAST(sourcep->dtypep()->skipRefp(), BasicDType);
        return basicp && !basicp->isEvent() && !basicp->isString() && !basicp->isOpaque();
    }

    // Why a source cannot be tracked (diagnostics)
    std::string whyNot(const AstVarScope* const sourcep) const {
        if (m_hasOpaqueWrites) return "opaque writes in design";
        if (!m_writers.count(sourcep)) return "not a source";
        if (hasMemberWriteName(sourcep, m_unknownIfaceNames)) {
            return "member written through a handle of unknown interface";
        }
        if (m_unsupported.count(sourcep)) {
            const auto why = m_unsupportedWhy.find(sourcep);
            return "unsupported write: " + (why != m_unsupportedWhy.end() ? why->second : "?");
        }
        if (hasIndirectWriter(sourcep)) {
            if (!m_trackIndirect) return "interface writer (indirect tracking off)";
            if (isIndirectBlocked(sourcep)) return "interface writer blocked";
        }
        if (!hasWriters(sourcep)) return "no writers";
        return "trackable";
    }

    static bool hasMemberWriteName(const AstVarScope* const sourcep,
                                   const std::unordered_set<std::string>& names) {
        const AstVar* const varp = sourcep->varp();
        return names.count(varp->name())
               || (!varp->origName().empty() && names.count(varp->origName()));
    }

    bool canTrack(const AstVarScope* const sourcep) const {
        if (hasMemberWriteName(sourcep, m_unknownIfaceNames)) return false;
        const auto found = m_writers.find(sourcep);
        if (m_hasOpaqueWrites || found == m_writers.end() || m_unsupported.count(sourcep)) {
            return false;
        }
        if (!hasIndirectWriter(sourcep)) {
            return !found->second.empty() || m_callWriters.count(sourcep)
                   || isNeverWritten(sourcep);
        }
        return m_trackIndirect && !isIndirectBlocked(sourcep) && hasWriters(sourcep);
    }

    AstVarScope* track(AstVarScope* const sourcep, AstCFunc* const initp,
                       const std::string& name) const {
        AstVarScope* const dirtyp = initp->scopep()->createTemp(name, 1);
        dirtyp->varp()->isInternal(true);
        dirtyp->varp()->noReset(true);
        initp->addStmtsp(util::setVar(dirtyp, 1));
        mark(sourcep, {dirtyp});
        return dirtyp;
    }

    // Set every flag in FLAGPS after each write of SOURCEP
    void mark(AstVarScope* const sourcep, const std::vector<AstVarScope*>& flagps) const {
        const auto makeMarks = [&flagps]() {
            AstNodeStmt* marksp = nullptr;
            for (AstVarScope* const flagp : flagps) {
                marksp = AstNode::addNext(marksp, util::setVar(flagp, 1));
            }
            return marksp;
        };
        for (const IfaceMember& key : indirectKeys(sourcep)) {
            const auto found = m_indirectWriters.find(key);
            if (found == m_indirectWriters.end()) continue;
            for (AstNodeAssign* const assignp : found->second) {
                assignp->addNextHere(makeMarks());
            }
        }
        const auto calls = m_callWriters.find(sourcep);
        if (calls != m_callWriters.end()) {
            for (AstNodeStmt* const stmtp : calls->second) stmtp->addNextHere(makeMarks());
        }
        for (AstNodeAssign* const assignp : m_writers.at(sourcep)) {
            AstNodeStmt* markp = makeMarks();
            // Avoid dirtying on repeated constant/copy assignments. Do not duplicate calls
            // or complex RHS calculations, or read storage whose reset was suppressed.
            // An old-value read in combinational or NBA post logic would add feedback
            // ordering edges. Only coroutine writers can use the conditional form.
            const AstVarRef* const wholep = VN_CAST(assignp->lhsp(), VarRef);
            if (m_conditionalWrites.count(assignp) && VN_IS(assignp, Assign) && wholep
                && wholep->varScopep() == sourcep && !sourcep->varp()->noReset()
                && !sourcep->varp()->noCReset()
                && (VN_IS(assignp->rhsp(), Const) || VN_IS(assignp->rhsp(), VarRef))) {
                AstNodeExpr* oldp = new AstVarRef{assignp->fileline(), sourcep, VAccess::READ};
                AstNodeExpr* valuep = assignp->rhsp()->cloneTree(false);
                if (const AstBasicDType* const dtypep
                    = VN_CAST(sourcep->dtypep()->skipRefp(), BasicDType)) {
                    if (dtypep->isDouble()) {
                        oldp = new AstRealToBits{assignp->fileline(), oldp};
                        valuep = new AstRealToBits{assignp->fileline(), valuep};
                    }
                }
                markp = new AstIf{assignp->fileline(),
                                  new AstNeq{assignp->fileline(), oldp, valuep}, markp};
                assignp->addHereThisAsNext(markp);
            } else {
                assignp->addNextHere(markp);
            }
        }
    }
};

// Pack independent module-value samples with the ordinary trigger-word builder.
// All comparisons precede previous-value updates, which read disjoint snapshots.
// 'namePrefix' keeps the snapshot and flag names of separate trigger kits distinct. With
// 'singleSample', the words are sampled at one point only, so write tracking needs no
// accumulate argument: an unwritten word simply has none of its owned bits set.
void coalesceModuleValueTriggers(AstCFunc* const funcp, AstVarScope* const targetp,
                                 const std::vector<AstAssign*>& samples, bool accumulate,
                                 AstVarScope* const accumulateVscp, AstCFunc* const initp,
                                 const std::vector<AstNode*>& writerRoots,
                                 const std::string& namePrefix = "__Vmodule",
                                 bool singleSample = false) {
    if (samples.empty()) return;
    struct WordValues final {
        std::vector<AstNodeExpr*> bits{TriggerKit::WORD_SIZE, nullptr};
        uint64_t mask = 0;
        std::vector<AstAssign*> updates;
        std::vector<AstVarScope*> sources;
    };
    std::map<uint32_t, WordValues> words;
    std::unordered_set<const AstVarScope*> previousScopes;
    std::unordered_set<const AstVarScope*> sourceScopes;
    size_t guardedCopies = 0;
    V3UniqueNames previousNames{namePrefix + "SamplePrev"};
    VNDeleter deleter;
    for (AstAssign* const samplep : samples) {
        AstSel* const selp = VN_AS(samplep->lhsp(), Sel);
        AstArraySel* const arrayp = VN_AS(selp->fromp(), ArraySel);
        UASSERT_OBJ(VN_AS(arrayp->fromp(), VarRef)->varScopep() == targetp, samplep,
                    "Unexpected value trigger target");
        const uint32_t word = VN_AS(arrayp->bitp(), Const)->toUInt();
        const uint32_t bit = VN_AS(selp->lsbp(), Const)->toUInt();
        UASSERT_OBJ(bit < TriggerKit::WORD_SIZE, samplep, "Invalid value trigger bit");
        WordValues& values = words[word];
        AstAssign* const updatep = VN_CAST(samplep->nextp(), Assign);
        UASSERT_OBJ(updatep, samplep, "Missing module snapshot copy");
        AstVarRef* const previousp = VN_CAST(updatep->lhsp(), VarRef);
        AstVarRef* const sourcep = VN_CAST(updatep->rhsp(), VarRef);
        UASSERT_OBJ(previousp && sourcep && samplep->rhsp()->isPure(), samplep,
                    "Expected pure scalar or packed module snapshot");
        AstVar* const previousVarp = previousp->varp();
        UASSERT_OBJ(previousVarp->isTemp(), previousp,
                    "Module snapshot must use compiler-owned temporary storage");
        // References are already linked by node identity. Keep origName for diagnostics,
        // but avoid repeating a complete hierarchy in every comparison and copy. Variable
        // ordering uses declaration order, type and MTask affinity, not this internal name.
        previousVarp->name(previousNames.get(""));
        previousVarp->editCountInc();
        UASSERT_OBJ(previousScopes.emplace(previousp->varScopep()).second, updatep,
                    "Module snapshots must be independent");
        sourceScopes.emplace(sourcep->varScopep());
        values.sources.push_back(sourcep->varScopep());
        values.updates.push_back(updatep);
        updatep->unlinkFrBack();
        ++guardedCopies;
        UASSERT_OBJ(!values.bits[bit], samplep, "Duplicate module value trigger");
        values.bits[bit] = accumulate ? VN_AS(samplep->rhsp(), Or)->rhsp()->unlinkFrBack()
                                      : samplep->rhsp()->unlinkFrBack();
        values.mask |= uint64_t{1} << bit;
        samplep->unlinkFrBack();
        deleter.pushDeletep(samplep);
    }
    for (const AstVarScope* const vscp : previousScopes) {
        UASSERT_OBJ(!sourceScopes.count(vscp), vscp,
                    "Module snapshot cannot alias a sampled SV source");
    }
    V3Stats::addStat("Scheduling, Module snapshot guarded copies", guardedCopies);
    V3Stats::addStat("Scheduling, Module snapshot compact names", guardedCopies);
    V3Stats::addStat("Scheduling, Module snapshot guarded words",
                     guardedCopies ? words.size() : 0);
    std::vector<AstVarScope*> sources;
    std::unordered_map<const AstVarScope*, size_t> sourceUses;
    for (const auto& entry : words) {
        for (AstVarScope* const sourcep : entry.second.sources) {
            sources.push_back(sourcep);
            ++sourceUses[sourcep];
        }
    }
    const ModuleValueWrites writers{sources, writerRoots};
    size_t dirtyWords = 0;
    size_t dirtySources = 0;
    AstNode* statementsp = nullptr;
    for (auto& entry : words) {
        const uint32_t word = entry.first;
        WordValues& values = entry.second;
        FileLine* const flp = funcp->fileline();
        // With --debug-trigger-dirty, a skipped word still checks its exact comparisons
        AstNodeExpr* checkp = nullptr;
        if (v3Global.opt.debugTriggerDirty()) {
            for (AstNodeExpr* const bitp : values.bits) {
                if (!bitp) continue;
                AstNodeExpr* const clonep = bitp->cloneTreePure(false);
                checkp = checkp ? static_cast<AstNodeExpr*>(new AstLogOr{flp, checkp, clonep})
                                : clonep;
            }
        }
        for (AstNodeExpr*& bitp : values.bits) {
            if (!bitp) bitp = new AstConst{flp, AstConst::BitFalse{}};
        }
        AstAssign* const packedp = TriggerKit::createSenTrigVecAssignment(targetp, values.bits);
        UASSERT_OBJ(!packedp->nextp(), packedp, "Expected one packed trigger word");
        AstArraySel* const lhsp = VN_AS(packedp->lhsp(), ArraySel);
        deleter.pushDeletep(lhsp->bitp()->unlinkFrBack());
        lhsp->bitp(new AstConst{flp, AstConst::WidthedValue{}, 32, word});
        if (accumulateVscp || accumulate || values.mask != ~uint64_t{0}) {
            AstNodeExpr* pendingp = new AstArraySel{
                flp, new AstVarRef{flp, targetp, VAccess::READ}, static_cast<int>(word)};
            if (accumulateVscp) {
                // Before resumption replace only the owned bits. After resumption retain
                // pending bits, including changes already observed at the earlier sample.
                AstNodeExpr* const retainedp
                    = new AstAnd{flp, pendingp->cloneTreePure(false),
                                 new AstConst{flp, AstConst::Unsized64{}, ~values.mask}};
                pendingp = new AstCond{flp, new AstVarRef{flp, accumulateVscp, VAccess::READ},
                                       pendingp, retainedp};
            } else if (!accumulate) {
                pendingp = new AstAnd{flp, pendingp,
                                      new AstConst{flp, AstConst::Unsized64{}, ~values.mask}};
            }
            packedp->rhsp(new AstOr{flp, pendingp, packedp->rhsp()->unlinkFrBack()});
        }
        AstNode* wordStmtsp = packedp;
        // Comparisons still run at every original sampling point. Zero owned
        // bits prove each private snapshot already has its current SV value.
        // Pending post-resume bits can only cause additional harmless copies.
        AstNodeExpr* changedp = new AstArraySel{flp, new AstVarRef{flp, targetp, VAccess::READ},
                                                static_cast<int>(word)};
        if (values.mask != ~uint64_t{0}) {
            changedp
                = new AstAnd{flp, changedp, new AstConst{flp, AstConst::Unsized64{}, values.mask}};
        }
        AstNode* copiesp = nullptr;
        for (AstAssign* const updatep : values.updates) {
            copiesp = AstNode::addNextNull(copiesp, updatep);
        }
        wordStmtsp = AstNode::addNextNull(
            wordStmtsp,
            new AstIf{flp, new AstNeq{flp, changedp, new AstConst{flp, AstConst::Unsized64{}, 0}},
                      copiesp});
        // A large word can amortize the flag reads; leave small words on the direct path.
        static constexpr size_t kMinimumDirtyWordSources = 8;
        const bool trackWrites
            = (accumulateVscp || singleSample) && values.sources.size() >= kMinimumDirtyWordSources
              && std::all_of(values.sources.begin(), values.sources.end(),
                             [&](const AstVarScope* const sourcep) {
                                 return sourceUses.at(sourcep) == 1 && writers.canTrack(sourcep);
                             });
        if (trackWrites) {
            AstNodeExpr* dirtyp = nullptr;
            for (AstVarScope* const sourcep : values.sources) {
                AstVarScope* const flagp = writers.track(
                    sourcep, initp, namePrefix + "SampleDirty" + cvtToStr(dirtySources++));
                AstNodeExpr* const refp = new AstVarRef{flp, flagp, VAccess::READ};
                dirtyp
                    = dirtyp ? static_cast<AstNodeExpr*>(new AstLogOr{flp, dirtyp, refp}) : refp;
                wordStmtsp = AstNode::addNextNull(wordStmtsp, util::setVar(flagp, 0));
            }
            AstNode* idleStmtsp = nullptr;
            AstNodeExpr* const oldp = new AstArraySel{
                flp, new AstVarRef{flp, targetp, VAccess::READ}, static_cast<int>(word)};
            AstNodeStmt* const clearp = new AstAssign{
                flp,
                new AstArraySel{flp, new AstVarRef{flp, targetp, VAccess::WRITE},
                                static_cast<int>(word)},
                new AstAnd{flp, oldp, new AstConst{flp, AstConst::Unsized64{}, ~values.mask}}};
            if (accumulateVscp) {
                idleStmtsp = new AstIf{
                    flp, new AstLogNot{flp, new AstVarRef{flp, accumulateVscp, VAccess::READ}},
                    clearp};
            } else {
                idleStmtsp = clearp;
            }
            if (checkp) {
                AstCStmt* const fatalp = new AstCStmt{flp};
                fatalp->add("VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Internal Error: trigger"
                            " dirty tracking missed a write to a word of "
                            + targetp->prettyName() + " (word " + cvtToStr(word) + ")\");");
                idleStmtsp = AstNode::addNextNull(idleStmtsp, new AstIf{flp, checkp, fatalp});
                checkp = nullptr;
            }
            wordStmtsp = new AstIf{flp, dirtyp, wordStmtsp, idleStmtsp};
            ++dirtyWords;
        }
        if (checkp) VL_DO_DANGLING(checkp->deleteTree(), checkp);
        statementsp = AstNode::addNextNull(statementsp, wordStmtsp);
    }
    V3Stats::addStat("Scheduling, Module snapshot dirty words", dirtyWords);
    V3Stats::addStat("Scheduling, Module snapshot dirty sources", dirtySources);
    if (funcp->stmtsp()) statementsp->addNext(funcp->stmtsp()->unlinkFrBackWithNext());
    funcp->addStmtsp(statementsp);
}

// Skip sense trigger words, and their previous-value updates, whose variables were not
// written since the last evaluation: every trigger in such a word is an edge or change of a
// variable equal to its previous value, so the word is zero and each update would copy equal
// values.  Each tracked word has one flag, set by every write of its variables and cleared
// after the computation, so an evaluation costs one test per word, and a write a few stores.
// Writes during the computation itself (from dynamic trigger evaluation) set the flags before
// the updates run, so the updates absorb them exactly as before.
void trackSenseWords(const TriggerKit& trigKit, AstCFunc* const initp,
                     const std::vector<AstNode*>& writerRoots) {
    if (!v3Global.opt.fTriggerDirty()) return;
    std::vector<AstVarScope*> sources;
    std::unordered_set<const AstVarScope*> seen;
    for (const TriggerKit::SenseWord& word : trigKit.senseWords()) {
        if (!word.m_eligible || !word.m_assignp) continue;
        for (AstVarScope* const vscp : word.m_sources) {
            if (seen.emplace(vscp).second) sources.push_back(vscp);
        }
    }
    if (sources.empty()) return;
    const ModuleValueWrites writers{sources, writerRoots};
    // Why eligible words are not tracked: words per blocking reason
    std::map<std::string, size_t> wordReasons;
    // Words whose every source is trackable, each with its flag
    std::unordered_map<const AstVarScope*, std::vector<AstVarScope*>> sourceFlags;
    std::vector<AstVarScope*> wordFlags;
    size_t eligibleWords = 0;
    for (size_t index = trigKit.nPreWords(); index < trigKit.senseWords().size(); ++index) {
        const TriggerKit::SenseWord& word = trigKit.senseWords()[index];
        if (!word.m_eligible || !word.m_assignp || word.m_sources.empty()) continue;
        ++eligibleWords;
        if (!std::all_of(word.m_sources.begin(), word.m_sources.end(),
                         [&](const AstVarScope* const vscp) { return writers.canTrack(vscp); })) {
            std::set<std::string> reasons;
            for (const AstVarScope* const vscp : word.m_sources) {
                if (writers.canTrack(vscp)) continue;
                const std::string why = writers.whyNot(vscp);
                UINFO(5, "Sense word " << index << " untracked: " << why << ": "
                                       << vscp->prettyName());
                reasons.emplace(why);
            }
            for (const std::string& why : reasons) ++wordReasons[why];
            continue;
        }
        AstVarScope* const flagp
            = initp->scopep()->createTemp("__VsenseWordDirty" + cvtToStr(wordFlags.size()), 1);
        flagp->varp()->isInternal(true);
        flagp->varp()->noReset(true);
        // The first evaluation computes every word
        initp->addStmtsp(util::setVar(flagp, 1));
        wordFlags.push_back(flagp);
        std::unordered_set<const AstVarScope*> used;
        for (AstVarScope* const vscp : word.m_sources) {
            if (used.emplace(vscp).second) sourceFlags[vscp].push_back(flagp);
        }
        AstAssign* const assignp = word.m_assignp;
        FileLine* const flp = assignp->fileline();
        AstNode* idlep = new AstAssign{flp, assignp->lhsp()->cloneTree(false),
                                       new AstConst{flp, AstConst::Unsized64{}, 0}};
        if (v3Global.opt.debugTriggerDirty()) {
            AstCStmt* const fatalp = new AstCStmt{flp};
            fatalp->add("VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Internal Error: trigger"
                        " dirty tracking missed a write to sense word "
                        + cvtToStr(index) + "\");");
            idlep = AstNode::addNextNull(
                idlep, new AstIf{flp,
                                 // Statement expressions only assign local temporaries
                                 new AstNeq{flp, assignp->rhsp()->cloneTree(false),
                                            new AstConst{flp, AstConst::Unsized64{}, 0}},
                                 fatalp});
        }
        AstIf* const ifp
            = new AstIf{flp, new AstVarRef{flp, flagp, VAccess::READ}, nullptr, idlep};
        assignp->replaceWith(ifp);
        ifp->addThensp(assignp);
    }
    // Every write of a tracked source sets the flag of each word containing it
    for (AstVarScope* const vscp : sources) {
        const auto it = sourceFlags.find(vscp);
        if (it != sourceFlags.end()) writers.mark(vscp, it->second);
    }
    // A previous-value update copies its sources: guard it with one flag per source (any
    // word containing the source, as every write sets them all)
    std::unordered_map<const AstVarScope*, size_t> flagIndex;
    for (size_t i = 0; i < wordFlags.size(); ++i) flagIndex.emplace(wordFlags[i], i);
    struct Guarded final {
        const TriggerKit::SenseUpdate* m_updatep;
        std::vector<AstVarScope*> m_flags;  // Ordered by word
    };
    std::vector<Guarded> guarded;
    for (const TriggerKit::SenseUpdate& update : trigKit.senseUpdates()) {
        if (update.m_sources.empty()) continue;
        std::vector<AstVarScope*> flags;
        bool tracked = true;
        for (AstVarScope* const vscp : update.m_sources) {
            const auto it = sourceFlags.find(vscp);
            if (it == sourceFlags.end()) {
                tracked = false;
                break;
            }
            AstVarScope* const flagp = it->second.front();
            if (std::find(flags.begin(), flags.end(), flagp) == flags.end()) {
                flags.push_back(flagp);
            }
        }
        if (!tracked) continue;
        std::sort(flags.begin(), flags.end(), [&](AstVarScope* ap, AstVarScope* bp) {
            return flagIndex.at(ap) < flagIndex.at(bp);
        });
        guarded.push_back({&update, std::move(flags)});
    }
    // Post updates run after the word computation and most words are clean, so the post
    // updates sharing a condition are moved into one test, ahead of any scheduler gate, at the
    // first one's place.  An update only moves earlier, past statements that must neither
    // write what it reads nor read what it writes.
    AstCFunc* const compp = trigKit.compBasep();
    std::unordered_map<const AstNode*, size_t> topIndex;
    {
        size_t i = 0;
        for (AstNode* nodep = compp->stmtsp(); nodep; nodep = nodep->nextp()) {
            topIndex.emplace(nodep, i++);
        }
    }
    // Statements whose effects are not all visible as variable references
    const auto isOpaque = [](const AstNode* nodep) {
        return nodep->exists([](const AstNode* np) {
            return VN_IS(np, NodeCCall) || VN_IS(np, CMethodHard) || VN_IS(np, CStmt)
                   || VN_IS(np, CExpr) || VN_IS(np, CMethodCall) || VN_IS(np, ExprStmt);
        });
    };
    // Movable post updates, each with the group segment it belongs to
    std::unordered_map<const TriggerKit::SenseUpdate*, size_t> movable;
    std::unordered_set<const AstNode*> movableStmts;
    size_t firstMovable = std::numeric_limits<size_t>::max();
    for (const Guarded& entry : guarded) {
        const TriggerKit::SenseUpdate& update = *entry.m_updatep;
        if (!update.m_post) continue;
        const auto it = topIndex.find(update.m_stmtp);
        if (it == topIndex.end() || isOpaque(update.m_stmtp)) continue;
        movable.emplace(&update, 0);
        movableStmts.emplace(update.m_stmtp);
        firstMovable = std::min(firstMovable, it->second);
    }
    if (!movable.empty()) {
        // Top level statements, from the first movable one on, accessing each variable
        std::unordered_map<const AstVarScope*, std::vector<size_t>> varWriters;
        std::unordered_map<const AstVarScope*, std::vector<size_t>> varReaders;
        std::unordered_map<const AstNode*, size_t> segment;
        size_t barriers = 0;
        for (AstNode* nodep = compp->stmtsp(); nodep; nodep = nodep->nextp()) {
            const size_t index = topIndex.at(nodep);
            if (index < firstMovable) continue;
            if (!movableStmts.count(nodep) && isOpaque(nodep)) ++barriers;
            segment[nodep] = barriers;
            nodep->foreach([&](const AstVarRef* refp) {
                for (auto* mapp : {&varWriters, &varReaders}) {
                    const bool isAccess = mapp == &varWriters ? refp->access().isWriteOrRW()
                                                           : refp->access().isReadOrRW();
                    if (!isAccess) continue;
                    std::vector<size_t>& indices = (*mapp)[refp->varScopep()];
                    if (indices.empty() || indices.back() != index) indices.push_back(index);
                }
            });
        }
        // Moving within the region reorders it against every other statement there that
        // writes what it reads or accesses what it writes
        const auto onlySelf = [](const std::vector<size_t>* indicesp, size_t index) {
            return !indicesp || (indicesp->size() == 1 && indicesp->front() == index);
        };
        for (auto it = movable.begin(); it != movable.end();) {
            const AstNodeStmt* const stmtp = it->first->m_stmtp;
            const size_t index = topIndex.at(stmtp);
            bool ok = true;
            stmtp->foreach([&](const AstVarRef* refp) {
                const auto wit = varWriters.find(refp->varScopep());
                const auto rit = varReaders.find(refp->varScopep());
                const std::vector<size_t>* const wp = wit == varWriters.end() ? nullptr : &wit->second;
                const std::vector<size_t>* const rp = rit == varReaders.end() ? nullptr : &rit->second;
                if (!onlySelf(wp, index)) ok = false;
                if (refp->access().isWriteOrRW() && !onlySelf(rp, index)) ok = false;
            });
            if (ok) {
                it->second = segment.at(stmtp);
                ++it;
            } else {
                it = movable.erase(it);
            }
        }
    }
    const auto newCond = [&](FileLine* flp, const std::vector<AstVarScope*>& flags) {
        AstNodeExpr* condp = nullptr;
        for (AstVarScope* const flagp : flags) {
            AstNodeExpr* const refp = new AstVarRef{flp, flagp, VAccess::READ};
            condp = condp ? static_cast<AstNodeExpr*>(new AstLogOr{flp, condp, refp}) : refp;
        }
        return condp;
    };
    // A skipped update must leave the value it would have stored
    const auto newCheck = [&](const TriggerKit::SenseUpdate& update) -> AstNodeStmt* {
        if (!v3Global.opt.debugTriggerDirty()) return nullptr;
        const AstAssign* const assignp = VN_CAST(update.m_updatep, Assign);
        const AstVarRef* const lhsp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
        if (!lhsp || !lhsp->dtypep()->skipRefp()->isIntegralOrPacked()) return nullptr;
        FileLine* const flp = update.m_updatep->fileline();
        AstCStmt* const fatalp = new AstCStmt{flp};
        fatalp->add("VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Internal Error: trigger"
                    " dirty tracking missed a write to a sense trigger update source\");");
        return new AstIf{flp,
                         new AstNeq{flp, new AstVarRef{flp, lhsp->varScopep(), VAccess::READ},
                                    assignp->rhsp()->cloneTree(false)},
                         fatalp};
    };
    size_t trackedUpdates = 0;
    size_t groupedUpdates = 0;
    std::map<std::vector<size_t>, AstIf*> groups;
    for (const Guarded& entry : guarded) {
        const TriggerKit::SenseUpdate& update = *entry.m_updatep;
        FileLine* const flp = update.m_updatep->fileline();
        ++trackedUpdates;
        const auto mit = movable.find(&update);
        if (mit == movable.end()) {
            AstNodeStmt* const updatep = update.m_updatep;
            AstIf* const ifp = new AstIf{flp, newCond(flp, entry.m_flags)};
            updatep->replaceWith(ifp);
            ifp->addThensp(updatep);
            if (AstNodeStmt* const checkp = newCheck(update)) ifp->addElsesp(checkp);
            continue;
        }
        ++groupedUpdates;
        std::vector<size_t> key{mit->second};
        for (AstVarScope* const flagp : entry.m_flags) key.push_back(flagIndex.at(flagp));
        AstNodeStmt* const stmtp = update.m_stmtp;
        AstIf*& groupp = groups[key];
        if (!groupp) {
            groupp = new AstIf{flp, newCond(flp, entry.m_flags)};
            stmtp->replaceWith(groupp);
        } else {
            stmtp->unlinkFrBack();
        }
        groupp->addThensp(stmtp);
        if (AstNodeStmt* checkp = newCheck(update)) {
            // Updates behind a scheduler gate are checked only where they would run
            if (const AstIf* const gatep = VN_CAST(stmtp, If)) {
                if (stmtp != update.m_updatep) {
                    checkp = new AstIf{flp, gatep->condp()->cloneTree(false), checkp};
                }
            }
            groupp->addElsesp(checkp);
        }
    }
    // Writes from here to the next evaluation remain pending
    for (AstVarScope* const flagp : wordFlags) {
        trigKit.compBasep()->addStmtsp(util::setVar(flagp, 0));
    }
    for (const auto& item : wordReasons) {
        V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger words blocked by "
                             + item.first,
                         item.second);
    }
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger words eligible",
                     eligibleWords);
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger words tracked",
                     wordFlags.size());
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger updates tracked",
                     trackedUpdates);
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger updates grouped",
                     groupedUpdates);
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger update groups",
                     groups.size());
    V3Stats::addStat("Scheduling, '" + trigKit.name() + "' sense trigger tracked sources",
                     sourceFlags.size());
}

// Emit one body for the pure module comparisons and their disjoint private snapshots.
// Both original sampling points call it; the argument changes only pending-bit retention.
void shareModuleValueTriggers(AstNetlist* const netlistp, AstCFunc* const beforep,
                              AstCFunc* const afterp, AstVarScope* const targetp,
                              const std::vector<AstAssign*>& samples,
                              const std::vector<AstAssign*>& lateSamples, AstCFunc* const initp,
                              const std::vector<AstNode*>& writerRoots) {
    UASSERT_OBJ(afterp && samples.size() == lateSamples.size(), beforep,
                "Shared module samples require both sampling points");
    VNDeleter deleter;
    for (size_t i = 0; i < samples.size(); ++i) {
        AstAssign* const latep = lateSamples[i];
        AstOr* const combinedp = VN_CAST(latep->rhsp(), Or);
        AstAssign* const updatep = VN_CAST(latep->nextp(), Assign);
        UASSERT_OBJ(combinedp && combinedp->rhsp()->sameTree(samples[i]->rhsp()), latep,
                    "Post-resume module comparison differs from the original sample");
        UASSERT_OBJ(updatep && updatep->sameTree(samples[i]->nextp()), latep,
                    "Post-resume module snapshot differs from the original update");
        updatep->unlinkFrBack();
        deleter.pushDeletep(updatep);
        latep->unlinkFrBack();
        deleter.pushDeletep(latep);
    }
    AstCFunc* const sharedp = util::makeTopFunction(netlistp, "_eval_module_value_samples", false);
    sharedp->dontCombine(true);
    sharedp->noLife(true);
    FileLine* const flp = sharedp->fileline();
    AstVar* const argp
        = new AstVar{flp, VVarType::BLOCKTEMP, "__Vaccumulate", netlistp->findBitDType()};
    argp->funcLocal(true);
    argp->direction(VDirection::INPUT);
    sharedp->addArgsp(argp);
    AstVarScope* const modep = new AstVarScope{flp, sharedp->scopep(), argp};
    sharedp->scopep()->addVarsp(modep);
    coalesceModuleValueTriggers(sharedp, targetp, samples, false, modep, initp, writerRoots);
    util::splitCheck(sharedp);
    const auto prependCall = [&](AstCFunc* const callerp, bool accumulate) {
        AstCCall* const callp = new AstCCall{flp, sharedp};
        callp->dtypeSetVoid();
        callp->addArgsp(accumulate ? new AstConst{flp, AstConst::BitTrue{}}
                                   : new AstConst{flp, AstConst::BitFalse{}});
        AstNode* const restp
            = callerp->stmtsp() ? callerp->stmtsp()->unlinkFrBackWithNext() : nullptr;
        callerp->addStmtsp(callp->makeStmt());
        if (restp) callerp->addStmtsp(restp);
    };
    prependCall(beforep, false);
    prependCall(afterp, true);
    V3Stats::addStat("Scheduling, shared module value sampler functions", 1);
    V3Stats::addStat("Scheduling, shared module value sampler call sites", 2);
}

// Preserve value changes from both before and after coroutine resumption. The
// value trigger builder prepends its comparison and previous-value update, so
// clone just those two statements immediately after building each trigger.
AstAssign* addPostResumeValueAssignment(const TriggerKit& trigKit, AstCFunc* const funcp) {
    AstAssign* const samplep = VN_AS(trigKit.compBasep()->stmtsp(), Assign);
    UASSERT_OBJ(samplep->nextp(), samplep, "Missing value trigger previous-value update");
    AstAssign* const latep = samplep->cloneTree(false);
    AstNodeExpr* const changedp = latep->rhsp()->unlinkFrBack();
    AstNodeExpr* const pendingp = latep->lhsp()->cloneTree(false);
    pendingp->foreach([](AstVarRef* const refp) { refp->access(VAccess::READ); });
    latep->rhsp(new AstOr{latep->fileline(), pendingp, changedp});
    funcp->addStmtsp(latep);
    funcp->addStmtsp(samplep->nextp()->cloneTree(false));
    return latep;
}

//============================================================================
// Helper that creates virtual interface value-change triggers

// A virtual interface member sample can join the shared module value sampler, and with it
// write-driven dirty tracking, when it has the same scalar or packed form as module values.
bool isSharedValueSample(const AstVarScope* const vscp) {
    static constexpr int kMaxValueBits = 128;
    const AstNodeDType* const dtypep = vscp->dtypep()->skipRefp();
    const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType);
    if (basicp && (basicp->isEvent() || basicp->isString())) return false;
    const bool isReal = basicp && basicp->isDouble();
    if (VN_IS(dtypep, UnpackArrayDType) || VN_IS(dtypep, DynArrayDType)
        || VN_IS(dtypep, QueueDType) || (!dtypep->isIntegralOrPacked() && !isReal)) {
        return false;
    }
    return dtypep->width() <= kMaxValueBits;
}

void addVirtIfaceTriggerAssignments(AstNetlist* netlistp, AstCFunc* initFuncp,
                                    const VirtIfaceTriggers& virtIfaceTriggers,
                                    uint32_t firstIndex, const TriggerKit& trigKit,
                                    bool clearEvents,
                                    AstCFunc* const postResumeValueFuncp = nullptr,
                                    const std::set<const AstVarScope*>* coveredp = nullptr,
                                    std::vector<AstAssign*>* const sharedSamplesp = nullptr,
                                    std::vector<AstAssign*>* const sharedPostSamplesp = nullptr) {
    uint32_t index = firstIndex;
    size_t shared = 0;
    for (const auto& entry : virtIfaceTriggers.m_triggers) {
        trigKit.addValueChangeTriggerAssignment(netlistp, initFuncp, entry.m_vscp, index);
        normalizeRealValueTrigger(trigKit, entry.m_vscp);
        if (postResumeValueFuncp && coveredp->count(entry.m_vscp)) {
            AstAssign* const samplep = VN_AS(trigKit.compBasep()->stmtsp(), Assign);
            AstAssign* const latep = addPostResumeValueAssignment(trigKit, postResumeValueFuncp);
            if (sharedSamplesp && isSharedValueSample(entry.m_vscp)) {
                sharedSamplesp->push_back(samplep);
                sharedPostSamplesp->push_back(latep);
                ++shared;
            }
        } else if (!postResumeValueFuncp && sharedSamplesp && !sharedPostSamplesp
                   && isSharedValueSample(entry.m_vscp)) {
            // Single sampling point: no post-resume copy to pair with
            sharedSamplesp->push_back(VN_AS(trigKit.compBasep()->stmtsp(), Assign));
            ++shared;
        }
        ++index;
    }
    if (sharedSamplesp) {
        V3Stats::addStat("Scheduling, virtual interface triggers in shared value samples", shared);
    }

    // Event VIF triggers read the event's fired flag directly.  Unlike ordinary event
    // sensitivities, they have no SenExprBuilder post update to clear that flag.  Clear it only
    // after every Active trigger has sampled it, otherwise one firing remains active forever.
    if (clearEvents) {
        for (const auto& entry : virtIfaceTriggers.m_triggers) {
            const AstBasicDType* const dtypep
                = VN_CAST(entry.m_vscp->dtypep()->skipRefp(), BasicDType);
            if (!dtypep || !dtypep->isEvent()) continue;
            FileLine* const flp = entry.m_vscp->fileline();
            AstCMethodHard* const clearp
                = new AstCMethodHard{flp, new AstVarRef{flp, entry.m_vscp, VAccess::WRITE},
                                     VCMethod::EVENT_CLEAR_FIRED};
            clearp->dtypeSetVoid();
            trigKit.compBasep()->addStmtsp(clearp->makeStmt());
        }
    }
}

// Order the combinational logic to create the settle loop
void createSettle(AstNetlist* netlistp, AstCFunc* const initFuncp, SenExprBuilder& senExprBulider,
                  LogicClasses& logicClasses) {
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval_settle", true);

    // Clone, because ordering is destructive, but we still need them for "_eval"
    LogicByScope comb = logicClasses.m_comb.clone();
    LogicByScope hybrid = logicClasses.m_hybrid.clone();

    // Nothing to do if there is no logic.
    // While this is rare in real designs, it reduces noise in small tests.
    if (comb.empty() && hybrid.empty()) return;

    // We have an extra trigger denoting this is the first iteration of the settle loop
    TriggerKit::ExtraTriggers extraTriggers;
    const uint32_t firstIterationTrigger = extraTriggers.allocate("first iteration");

    // Gather the relevant sensitivity expressions and create the trigger kit
    const auto& senTreeps = getSenTreesUsedBy({&comb, &hybrid});
    const TriggerKit trigKit = TriggerKit::create(
        netlistp, initFuncp, senExprBulider, {}, senTreeps, {}, "stl", extraTriggers, true, false);

    // Remap sensitivities (comb has none, so only do the hybrid)
    remapSensitivities(hybrid, trigKit.mapVec());

    // Create the inverse map from trigger ref AstSenTree to original AstSenTree
    V3Order::TrigToSenMap trigToSen;
    invertAndMergeSenTreeMap(trigToSen, trigKit.mapVec());

    // First trigger is for pure combinational triggers (first iteration)
    AstSenTree* const inputChanged
        = trigKit.newExtraTriggerSenTree(trigKit.vscp(), firstIterationTrigger);

    // Create and the body function
    AstCFunc* const stlFuncp = V3Order::order(
        netlistp, {&comb, &hybrid}, trigToSen, "stl", false, true,
        [=](const AstVarScope*, std::vector<AstSenTree*>& out) { out.push_back(inputChanged); });
    util::splitCheck(stlFuncp);

    // Create the eval loop
    const EvalLoop stlLoop = createEvalLoop(  //
        netlistp, "stl", "Settle", /* slow: */ true, trigKit,
        // Use trigger
        trigKit.vscp(), nullptr,
        // Explicit condition
        // Inner loop statements
        nullptr,
        // Prep statements: Compute the current 'stl' triggers
        [&trigKit] {
            AstNodeStmt* const stmtp = trigKit.newCompBaseCall();
            if (stmtp) stmtp->addNext(trigKit.newDumpCall(trigKit.vscp(), trigKit.name(), true));
            return stmtp;
        }(),
        // Work statements: Invoke the 'stl' function
        util::callVoidFunc(stlFuncp));

    // Add the first iteration trigger to the trigger computation function
    trigKit.addExtraTriggerAssignment(stlLoop.firstIterp, firstIterationTrigger, false);
    util::splitCheck(trigKit.compBasep());

    // Add the eval loop to the top function
    funcp->addStmtsp(stlLoop.stmtsp);
}

//============================================================================
// Order the replicated combinational logic to create the 'ico' region

AstNode* createInputCombLoop(AstNetlist* netlistp, AstCFunc* const initFuncp,
                             SenExprBuilder& senExprBuilder, LogicByScope& logic,
                             const VirtIfaceTriggers& virtIfaceTriggers,
                             const std::vector<AstNode*>& writerRoots) {
    // Nothing to do if no combinational logic is sensitive to top level inputs
    if (logic.empty()) return nullptr;

    // SystemC only: Any top level inputs feeding a combinational logic must be marked,
    // so we can make them sc_sensitive
    if (v3Global.opt.systemC()) {
        logic.foreachLogic([](AstNode* logicp) {
            logicp->foreach([](AstVarRef* refp) {
                if (refp->access().isWriteOnly()) return;
                AstVarScope* const vscp = refp->varScopep();
                if (vscp->scopep()->isTop() && vscp->varp()->isNonOutput()) {
                    vscp->varp()->scSensitive(true);
                }
            });
        });
    }

    // We have some extra trigger denoting external conditions
    AstVarScope* const dpiExportTriggerVscp = netlistp->dpiExportTriggerp();
    const VirtIfaceTriggers referencedVirtIfaceTriggers
        = virtIfaceTriggers.referencedBy({&logic}, "ico");

    TriggerKit::ExtraTriggers extraTriggers;
    const uint32_t firstIterationTrigger = extraTriggers.allocate("first iteration");
    const uint32_t dpiExportTriggerIndex = dpiExportTriggerVscp
                                               ? extraTriggers.allocate("DPI export trigger")
                                               : std::numeric_limits<uint32_t>::max();
    const uint32_t firstVifTriggerIndex = extraTriggers.size();
    for (const auto& entry : referencedVirtIfaceTriggers.m_triggers) {
        extraTriggers.allocate("virtual interface member: " + entry.m_ifacep->name() + "."
                               + entry.m_memberp->name());
    }

    // Create the input change detect SenTrees.
    // If there is a lot of combinationallogic hanging of the top level inputs, we can save
    // a lot of work by only evaluating it if an input has actually changed. This in
    // paticular helps hierarchical models partitioned across combinaitonal boundaries.
    // The change detect itself should be fairly cheap otherwise so alway do it.
    // For correctness, don't create a change detect for top level inputs also written
    // by the design, as the change detect 'previous value' would get out of sync.
    // Also omit a SenTree for types that don't have the required '!=' operator.
    // Any signal that does not have an explicit change detect trigger will fall back to
    // using the 'first iteration' trigger, same as if this optimization was disabled.
    std::unordered_map<const AstVarScope*, AstSenTree*> inp2changedp;
    std::vector<AstSenTree*> icoChangeSenTreeps;
    if (v3Global.opt.fIcoChangeDetect().isTrue()) {
        FileLine* const flp = netlistp->fileline();
        AstScope* const scopep = netlistp->topScopep()->scopep();
        for (AstVarScope* vscp = scopep->varsp(); vscp; vscp = VN_AS(vscp->nextp(), VarScope)) {
            // Only for top level ports, assume outputs don't change externally
            if (!vscp->varp()->isPrimaryInish()) continue;
            // Don't do if written by the design - wouldn't update the change detect 'prev' value
            if (vscp->varp()->icoMaybeWritten()) continue;
            // Don't do if forceable, as we can't see the actual value - this is belt and braces
            if (vscp->varp()->isForced()) continue;
            // Can't handle unpacked arrays (they have special types when primary input)
            if (VN_IS(vscp->dtypep()->skipRefp(), UnpackArrayDType)) continue;
            // Similarly to arrays, can't handle SystemC types
            if (vscp->varp()->isSc()) continue;
            // Create a sen tree triggered when this input changes
            AstSenTree*& senTreepr = inp2changedp[vscp];
            UASSERT_OBJ(!senTreepr, vscp, "Duplicate input change detect trigger");
            AstVarRef* const refp = new AstVarRef{flp, vscp, VAccess::READ};
            AstSenItem* const senItemp = new AstSenItem{flp, VEdgeType::ET_CHANGED, refp};
            senTreepr = new AstSenTree{flp, senItemp};
            icoChangeSenTreeps.push_back(senTreepr);
        }
    }
    V3Stats::addStat("Scheduling, 'ico' change detect triggers", icoChangeSenTreeps.size());

    // Gather the relevant sensitivity expressions and create the trigger kit
    std::vector<const AstSenTree*> senTreeps = getSenTreesUsedBy({&logic});
    senTreeps.insert(senTreeps.end(), icoChangeSenTreeps.begin(), icoChangeSenTreeps.end());
    const TriggerKit trigKit
        = TriggerKit::create(netlistp, initFuncp, senExprBuilder, {}, senTreeps, {}, "ico",
                             extraTriggers, false, false);
    std::ignore = senExprBuilder.getAndClearResults();

    if (dpiExportTriggerVscp) {
        trigKit.addExtraTriggerAssignment(dpiExportTriggerVscp, dpiExportTriggerIndex);
    }
    std::vector<AstAssign*> icoSamples;
    addVirtIfaceTriggerAssignments(netlistp, initFuncp, referencedVirtIfaceTriggers,
                                   firstVifTriggerIndex, trigKit, false, nullptr, nullptr,
                                   v3Global.opt.fTriggerDirty() ? &icoSamples : nullptr, nullptr);
    if (!icoSamples.empty()) {
        // The 'ico' logic is ordered below, so it is still among the writer roots
        std::vector<AstNode*> roots = writerRoots;
        for (const auto& entry : logic) roots.push_back(entry.second);
        coalesceModuleValueTriggers(trigKit.compBasep(), trigKit.vscp(), icoSamples, false,
                                    nullptr, initFuncp, roots, "__Vico", true);
    }

    // Remap sensitivities
    remapSensitivities(logic, trigKit.mapVec());
    for (auto& pair : inp2changedp) pair.second = trigKit.mapVec().at(pair.second);

    // Create the inverse map from trigger ref AstSenTree to original AstSenTree
    V3Order::TrigToSenMap trigToSen;
    invertAndMergeSenTreeMap(trigToSen, trigKit.mapVec());

    // The 'first iteration' trigger for top level inputs - lazy constructed only if needed
    AstSenTree* firstIterTriggerp = nullptr;

    // The DPI Export trigger
    AstSenTree* const dpiExportTriggered
        = dpiExportTriggerVscp
              ? trigKit.newExtraTriggerSenTree(trigKit.vscp(), dpiExportTriggerIndex)
              : nullptr;
    const auto& vifVscpToSensIco = referencedVirtIfaceTriggers.makeVscpToSensMap(
        trigKit, firstVifTriggerIndex, trigKit.vscp());

    const IfaceMemberDomains memberDomainsIco
        = makeIfaceMemberDomains(vifVscpToSensIco, referencedVirtIfaceTriggers);
    // Create and Order the body function
    AstCFunc* const icoFuncp = V3Order::order(
        netlistp, {&logic}, trigToSen, "ico", false, false,
        [&](const AstVarScope* vscp, std::vector<AstSenTree*>& out) {
            AstVar* const varp = vscp->varp();
            // If it has an explicit change detect trigger, use that,
            // otherwise fall back to using the 'first iteration' trigger
            auto it = inp2changedp.find(vscp);
            if (it != inp2changedp.end()) {
                out.push_back(it->second);
            } else if (varp->isPrimaryInish() || varp->isSigUserRWPublic() || varp->sampled()) {
                if (!firstIterTriggerp) {
                    firstIterTriggerp
                        = trigKit.newExtraTriggerSenTree(trigKit.vscp(), firstIterationTrigger);
                }
                out.push_back(firstIterTriggerp);
            }
            // Add other triggers
            if (varp->isWrittenByDpi()) out.push_back(dpiExportTriggered);
            if (vscp->varp()->sensIfacep() || vscp->varp()->isVirtIface()) {
                const auto& ifaceTriggered = findTriggeredIface(vscp, vifVscpToSensIco);
                out.insert(out.end(), ifaceTriggered.begin(), ifaceTriggered.end());
            }
        },
        [&](const V3Order::VirtIfaceMemberReads& reads, std::vector<AstSenTree*>& out) {
            addIfaceMemberDomains(reads, memberDomainsIco, out);
        });
    util::splitCheck(icoFuncp);

    // Create the eval loop
    const EvalLoop icoLoop = createEvalLoop(  //
        netlistp, "ico", "Input combinational", /* slow: */ false, trigKit,
        // Use trigger
        trigKit.vscp(), nullptr,
        // Inner loop statements
        nullptr,
        // Prep statements: Compute the current 'ico' triggers
        [&trigKit] {
            AstNodeStmt* const stmtp = trigKit.newCompBaseCall();
            if (stmtp) stmtp->addNext(trigKit.newDumpCall(trigKit.vscp(), trigKit.name(), true));
            return stmtp;
        }(),
        // Work statements: Invoke the 'ico' function
        util::callVoidFunc(icoFuncp));

    // Add the first iteration trigger to the trigger computation function - if used
    if (firstIterTriggerp) {
        trigKit.addExtraTriggerAssignment(icoLoop.firstIterp, firstIterationTrigger, false);
    }
    // Split only after all extra triggers have been added, including virtual-interface members.
    util::splitCheck(trigKit.compBasep());

    // Release temporary input change detect SenTrees
    for (AstSenTree* const senTreep : icoChangeSenTreeps) senTreep->deleteTree();
    icoChangeSenTreeps.clear();

    return icoLoop.stmtsp;
}

//============================================================================
// EvalKit groups items that have to be passed to createEval() for a given eval region

struct EvalKit final {
    // The AstVarScope representing the region's trigger vector
    AstVarScope* const m_vscp = nullptr;
    // The AstCFunc that evaluates the region's logic
    AstCFunc* const m_funcp = nullptr;
    // Is this kit used/required?
    bool empty() const { return !m_funcp; }
};

//============================================================================
// Bolt together parts to create the top level _eval function

void createEval(AstNetlist* netlistp,  //
                AstNode* icoLoop,  //
                const TriggerKit& trigKit,  //
                const EvalKit& actKit,  //
                const EvalKit& nbaKit,  //
                const EvalKit& obsKit,  //
                const EvalKit& reactKit,  //
                AstVarScope* processSchedulerp,  // Active process scheduler, if any
                AstVarScope* observedSchedulerp,  // Deferred assertion Observed scheduler
                AstVarScope* reactiveSchedulerp,  // Program-block Reactive scheduler, if any
                AstCFunc* initialReactiveFuncp,  // Program initial blocks, if any
                AstVarScope* initialReactivePendingp,  // One-shot Reactive startup flag
                AstCFunc* postponedFuncp,  //
                AstCFunc* const postResumeValueFuncp,  // Sample writes made by resumed processes
                TimingKit& timingKit  //
) {
    FileLine* const flp = netlistp->fileline();

    // Grab the delay scheduler variable, if any
    AstVarScope* const delaySchedVscp = timingKit.getDelayScheduler(netlistp);

    // 'createResume' consumes the contents that 'createReady' needs, so do the right order
    AstCCall* const timingReadyp = timingKit.createReady(netlistp);
    AstCCall* const timingResumep = timingKit.createResume(netlistp);

    AstNodeExpr* actCondp = nullptr;
    if (processSchedulerp) {
        AstCExpr* const awaitingp = new AstCExpr{flp, AstCExpr::Pure{}};
        awaitingp->add(new AstVarRef{flp, processSchedulerp, VAccess::READ});
        awaitingp->add(".awaiting()");
        awaitingp->dtypeSetBit();
        actCondp = awaitingp;
    }
    if (actKit.m_vscp) {
        AstNodeExpr* const triggerp = trigKit.newAnySetCall(actKit.m_vscp);
        actCondp = actCondp ? new AstLogOr{flp, triggerp, actCondp} : triggerp;
    }

    // Create the active eval loop
    EvalLoop topLoop = createEvalLoop(  //
        netlistp, "act", "Active", /* slow: */ false, trigKit,
        // Run for region triggers or deferred module/interface processes.
        nullptr, actCondp,
        // Inner loop statements
        nullptr,
        // Prep statements
        [&]() {
            // Compute the current 'act' triggers - the NBA triggers are the latched value
            AstNodeStmt* stmtsp = trigKit.newCompBaseCall();
            AstNodeStmt* const dumpp
                = stmtsp ? trigKit.newDumpCall(trigKit.vscp(), trigKit.name(), true) : nullptr;
            // Mark as ready for triggered awaits
            if (timingReadyp) stmtsp = AstNode::addNext(stmtsp, timingReadyp->makeStmt());
            if (AstVarScope* const vscAccp = trigKit.vscAccp()) {
                stmtsp = AstNode::addNext(stmtsp, trigKit.newOrIntoCall(actKit.m_vscp, vscAccp));
            }
            stmtsp = AstNode::addNext(stmtsp, trigKit.newCompExtCall(nbaKit.m_vscp));
            stmtsp = AstNode::addNext(stmtsp, dumpp);
            // Latch the 'act' triggers under the 'nba' triggers
            stmtsp = AstNode::addNext(stmtsp, trigKit.newOrIntoCall(nbaKit.m_vscp, actKit.m_vscp));
            //
            return stmtsp;
        }(),
        // Work statements
        [&]() {
            AstNodeStmt* workp = nullptr;
            if (AstVarScope* const actAccp = trigKit.vscAccp()) {
                AstCMethodHard* const cCallp = new AstCMethodHard{
                    flp, new AstVarRef{flp, actAccp, VAccess::WRITE}, VCMethod::UNPACKED_FILL,
                    new AstConst{flp, AstConst::Unsized64{}, 0}};
                cCallp->dtypeSetVoid();
                workp = AstNode::addNext(workp, cCallp->makeStmt());
            }
            const auto createProcessResume = [&]() {
                AstCStmt* const resumep = new AstCStmt{flp};
                resumep->add(new AstVarRef{flp, processSchedulerp, VAccess::READWRITE});
                resumep->add(".resume();");
                return resumep;
            };
            AstNodeStmt* triggeredWorkp = nullptr;
            // Resume triggered timing schedulers
            if (timingResumep) {
                triggeredWorkp = AstNode::addNext(triggeredWorkp, timingResumep->makeStmt());
            }
            // Timing schedulers enqueue processes. Resume them before evaluating Active logic so
            // the logic observes writes performed by those processes in the same iteration.
            if (processSchedulerp) {
                triggeredWorkp = AstNode::addNext(triggeredWorkp, createProcessResume());
            }
            // Resumed processes can write after the initial trigger sample. Update
            // exact value domains before Active logic, and preserve them for NBA.
            if (postResumeValueFuncp) {
                triggeredWorkp
                    = AstNode::addNext(triggeredWorkp, util::callVoidFunc(postResumeValueFuncp));
                triggeredWorkp = AstNode::addNext(
                    triggeredWorkp, trigKit.newOrIntoCall(nbaKit.m_vscp, actKit.m_vscp));
            }
            // Invoke the 'act' function
            if (actKit.m_funcp) {
                triggeredWorkp
                    = AstNode::addNext(triggeredWorkp, util::callVoidFunc(actKit.m_funcp));
            }
            if (processSchedulerp && triggeredWorkp) {
                AstIf* const ifp
                    = new AstIf{flp, trigKit.newAnySetCall(actKit.m_vscp), triggeredWorkp};
                // A process can also be queued without a static trigger, for example by
                // process::resume(). The Active loop condition already accounts for this case.
                AstNodeStmt* untriggeredWorkp = createProcessResume();
                if (postResumeValueFuncp) {
                    untriggeredWorkp = AstNode::addNext(untriggeredWorkp,
                                                        util::callVoidFunc(postResumeValueFuncp));
                    untriggeredWorkp = AstNode::addNext(
                        untriggeredWorkp, trigKit.newOrIntoCall(nbaKit.m_vscp, actKit.m_vscp));
                    if (actKit.m_funcp) {
                        untriggeredWorkp = AstNode::addNext(untriggeredWorkp,
                                                            util::callVoidFunc(actKit.m_funcp));
                    }
                }
                ifp->addElsesp(untriggeredWorkp);
                workp = AstNode::addNext(workp, ifp);
            } else {
                workp = AstNode::addNext(workp, triggeredWorkp);
            }
            //
            return workp;
        }());

    // Create if there are any delays, so we can check at runtime if a #0 is unexpected
    if (delaySchedVscp) {
        topLoop = createEvalLoop(  //
            netlistp, "inact", "Inactive", /* slow: */ false, trigKit,
            // Use explicit condition
            nullptr,
            [&]() {
                // Run if any zero delays are pending
                AstNodeExpr* const callp
                    = new AstCMethodHard{flp, new AstVarRef{flp, delaySchedVscp, VAccess::READ},
                                         VCMethod::SCHED_AWAITING_ZERO_DELAY};
                callp->dtypeSetBit();
                return callp;
            }(),
            // Inner loop statements
            topLoop.stmtsp,
            // Prep statements
            nullptr,
            // Work statements
            [&]() -> AstNodeStmt* {
                if (v3Global.usesZeroDelay()) {
                    // Resume processes watiting for #0 delay
                    AstCMethodHard* const callp = new AstCMethodHard{
                        flp, new AstVarRef{flp, delaySchedVscp, VAccess::READWRITE},
                        VCMethod::SCHED_RESUME_ZERO_DELAY};
                    callp->dtypeSetVoid();
                    return callp->makeStmt();
                } else {
                    // Assumption was that the design doesn't use #0 delays.
                    // Die at run-time if it does.
                    AstCStmt* const stmtp = new AstCStmt{flp};
                    const FileLine* const locp = netlistp->topModulep()->fileline();
                    const std::string& file = VIdProtect::protect(locp->filename());
                    const std::string& line = std::to_string(locp->lineno());
                    stmtp->add(
                        "VL_FATAL_MT(\"" + V3OutFormatter::quoteNameControls(file) + "\", " + line
                        + ", \"\", \"ZERODLY: Design Verilated with '--no-sched-zero-delay', "
                        + "but #0 delay executed at runtime\");");
                    return stmtp;
                }
            }());
    }

    // Create the NBA eval loop, which is the default top level loop.
    topLoop = createEvalLoop(  //
        netlistp, "nba", "NBA", /* slow: */ false, trigKit,
        // Use trigger
        nbaKit.m_vscp, nullptr,
        // Inner loop statements
        topLoop.stmtsp,
        // Prep statements
        nullptr,
        // Work statements
        [&]() {
            AstNodeStmt* workp = nullptr;
            // Latch the 'nba' trigger flags under the following region's trigger flags
            if (!obsKit.empty()) {
                workp = trigKit.newOrIntoCall(obsKit.m_vscp, nbaKit.m_vscp);
            } else if (!reactKit.empty()) {
                workp = trigKit.newOrIntoCall(reactKit.m_vscp, nbaKit.m_vscp);
            }
            // Invoke the 'nba' function
            workp = AstNode::addNext(workp, util::callVoidFunc(nbaKit.m_funcp));
            // Clear the 'nba' triggers
            workp = AstNode::addNext(workp, trigKit.newClearCall(nbaKit.m_vscp));
            //
            return workp;
        }(),
        // Extra work (not conditional on having had a fired trigger)
        [&](AstVarScope* continuep) -> AstNodeStmt* {
            // Check if any dynamic NBAs are pending, if there are any in the design
            if (!netlistp->nbaEventp()) return nullptr;
            AstVarScope* const nbaEventp = netlistp->nbaEventp();
            AstVarScope* const nbaEventTriggerp = netlistp->nbaEventTriggerp();
            UASSERT(nbaEventTriggerp, "NBA event trigger var should exist");
            netlistp->nbaEventp(nullptr);
            netlistp->nbaEventTriggerp(nullptr);

            // If a dynamic NBA is pending, clear the pending flag and fire the ready event
            AstIf* const ifp = new AstIf{flp, new AstVarRef{flp, nbaEventTriggerp, VAccess::READ}};
            ifp->addThensp(util::setVar(continuep, 1));
            ifp->addThensp(util::setVar(nbaEventTriggerp, 0));
            AstCStmt* const firep = new AstCStmt{flp};
            firep->add(v3Global.opt.outputGroupsLibrary() > 0
                           ? EmitCUtil::symsFireEventAccessorName() + "(vlSymsp, "
                           : "vlSymsp->fireEvent(");
            firep->add(new AstVarRef{flp, nbaEventp, VAccess::WRITE});
            firep->add(");");
            ifp->addThensp(firep);
            return ifp;
        });

    if (!obsKit.empty() || observedSchedulerp) {
        AstNodeExpr* obsCondp = nullptr;
        if (observedSchedulerp) {
            AstCExpr* const awaitingp = new AstCExpr{flp, AstCExpr::Pure{}};
            awaitingp->add(new AstVarRef{flp, observedSchedulerp, VAccess::READ});
            awaitingp->add(".awaiting()");
            awaitingp->dtypeSetBit();
            obsCondp = awaitingp;
        }
        if (obsKit.m_vscp) {
            AstNodeExpr* const triggerp = trigKit.newAnySetCall(obsKit.m_vscp);
            obsCondp = obsCondp ? new AstLogOr{flp, triggerp, obsCondp} : triggerp;
        }
        // Create the Observed eval loop, which becomes the top level loop.
        topLoop = createEvalLoop(  //
            netlistp, "obs", "Observed", /* slow: */ false, trigKit,
            // Run for static Observed triggers or deferred assertion reports.
            nullptr, obsCondp,
            // Inner loop statements
            topLoop.stmtsp,
            // Prep statements
            nullptr,
            // Work statements
            [&]() {
                AstNodeStmt* workp = nullptr;
                if (observedSchedulerp) {
                    AstCStmt* const resumep = new AstCStmt{flp};
                    resumep->add(new AstVarRef{flp, observedSchedulerp, VAccess::READWRITE});
                    resumep->add(".resume();");
                    workp = resumep;
                }
                // Latch the Observed trigger flags under the Reactive trigger flags
                if (!reactKit.empty() && obsKit.m_vscp) {
                    workp = AstNode::addNext(
                        workp, trigKit.newOrIntoCall(reactKit.m_vscp, obsKit.m_vscp));
                }
                // Invoke the 'obs' function
                if (obsKit.m_funcp) {
                    workp = AstNode::addNext(workp, util::callVoidFunc(obsKit.m_funcp));
                }
                // Clear the 'obs' triggers
                if (obsKit.m_vscp) {
                    workp = AstNode::addNext(workp, trigKit.newClearCall(obsKit.m_vscp));
                }
                //
                return workp;
            }());
    }

    if (!reactKit.empty() || reactiveSchedulerp || initialReactiveFuncp) {
        AstNodeExpr* reactCondp = nullptr;
        if (initialReactivePendingp) {
            reactCondp = new AstVarRef{flp, initialReactivePendingp, VAccess::READ};
        }
        if (reactiveSchedulerp) {
            AstCExpr* const awaitingp = new AstCExpr{flp, AstCExpr::Pure{}};
            awaitingp->add(new AstVarRef{flp, reactiveSchedulerp, VAccess::READ});
            awaitingp->add(".awaiting()");
            awaitingp->dtypeSetBit();
            if (reactCondp) {
                reactCondp = new AstLogOr{flp, reactCondp, awaitingp};
            } else {
                reactCondp = awaitingp;
            }
        }
        if (!reactKit.empty()) {
            AstNodeExpr* const triggerp = trigKit.newAnySetCall(reactKit.m_vscp);
            reactCondp = reactCondp ? new AstLogOr{flp, triggerp, reactCondp} : triggerp;
        }
        // Create the Reactive eval loop, which becomes the top level loop.
        topLoop = createEvalLoop(  //
            netlistp, "react", "Reactive", /* slow: */ false, trigKit,
            // Run for region triggers or deferred program processes.
            nullptr, reactCondp,
            // Inner loop statements
            topLoop.stmtsp,
            // Prep statements
            nullptr,
            // Work statements
            [&]() {
                AstNodeStmt* workp = nullptr;
                // Program initial blocks are one-shot Reactive events at time zero.
                if (initialReactiveFuncp) {
                    AstIf* const ifp = new AstIf{
                        flp, new AstVarRef{flp, initialReactivePendingp, VAccess::READ}};
                    ifp->addThensp(util::setVar(initialReactivePendingp, 0));
                    ifp->addThensp(util::callVoidFunc(initialReactiveFuncp));
                    workp = ifp;
                }
                // Resume program-block processes before other Reactive region work.
                if (reactiveSchedulerp) {
                    AstCStmt* const resumep = new AstCStmt{flp};
                    resumep->add(new AstVarRef{flp, reactiveSchedulerp, VAccess::READWRITE});
                    resumep->add(".resume();");
                    workp = AstNode::addNextNull(workp, resumep);
                }
                // Invoke the 'react' function
                if (reactKit.m_funcp) {
                    workp = AstNode::addNextNull(workp, util::callVoidFunc(reactKit.m_funcp));
                }
                // Clear the 'react' triggers
                if (reactKit.m_vscp) {
                    workp = AstNode::addNext(workp, trigKit.newClearCall(reactKit.m_vscp));
                }
                return workp;
            }());
    }

    // Now that we have build the loops, create the main 'eval' function
    AstCFunc* const funcp = util::makeTopFunction(netlistp, "_eval", false);
    netlistp->evalp(funcp);

    if (v3Global.opt.profExec()) funcp->addStmtsp(AstCStmt::profExecSectionPush(flp, "eval"));

    // Start with the ico loop, if any
    if (icoLoop) funcp->addStmtsp(icoLoop);

    // Execute the top level eval loop
    funcp->addStmtsp(topLoop.stmtsp);

    // Add the Postponed eval call
    if (postponedFuncp) funcp->addStmtsp(util::callVoidFunc(postponedFuncp));

    if (v3Global.opt.profExec()) funcp->addStmtsp(AstCStmt::profExecSectionPop(flp, "eval"));
}

}  // namespace

//============================================================================
// Helper that builds virtual interface trigger sentrees

VirtIfaceTriggers::VscpSensMap VirtIfaceTriggers::makeVscpToSensMap(const TriggerKit& trigKit,
                                                                    uint32_t firstIndex,
                                                                    AstVarScope* trigVscp) const {
    VscpSensMap map;
    uint32_t index = firstIndex;
    for (const auto& entry : m_triggers) {
        map.emplace(entry.m_vscp, trigKit.newExtraTriggerSenTree(trigVscp, index));
        ++index;
    }
    return map;
}

std::unordered_map<const AstSenTree*, AstSenTree*>
cloneMapWithNewTriggerReferences(const std::unordered_map<const AstSenTree*, AstSenTree*>& map,
                                 AstVarScope* vscp) {
    AstTopScope* const topScopep = v3Global.rootp()->topScopep();
    // Label global SenTrees by the order they are in the Ast
    const VNUser1InUse user1InUse;
    int n = 0;
    for (AstNode* nodep = topScopep->senTreesp(); nodep; nodep = nodep->nextp()) nodep->user1(++n);
    // Sort map by key order for determinism
    using Pair = std::pair<const AstSenTree*, AstSenTree*>;
    std::vector<Pair> pairs{map.begin(), map.end()};
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {  //
        return a.first->user1() < b.first->user1();
    });
    // Replace references in each mapped value with a reference to the given vscp
    for (Pair& pair : pairs) {
        pair.second = pair.second->cloneTree(false);
        pair.second->foreach([&](AstVarRef* refp) {
            UASSERT_OBJ(refp->access() == VAccess::READ, refp, "Should be read ref");
            refp->replaceWith(new AstVarRef{refp->fileline(), vscp, VAccess::READ});
            VL_DO_DANGLING(refp->deleteTree(), refp);
        });
        topScopep->addSenTreesp(pair.second);
    }
    // Convert back to map
    return std::unordered_map<const AstSenTree*, AstSenTree*>{pairs.begin(), pairs.end()};
}

//============================================================================
// Top level entry-point to scheduling

void schedule(AstNetlist* netlistp) {
    const auto addSizeStat = [](const string& name, const LogicByScope& lbs) {
        uint64_t size = 0;
        lbs.foreachLogic([&](AstNode* nodep) { size += nodep->nodeCount(); });
        V3Stats::addStat("Scheduling, " + name, size);
    };

    // Step 0. Prepare external domains for timing and virtual interfaces
    // Create extra triggers for virtual interfaces
    const auto& virtIfaceTriggers = makeVirtIfaceTriggers(netlistp);
    // Prepare timing-related logic and external domains
    TimingKit timingKit = prepareTiming(netlistp);

    // Step 1. Gather and classify all logic in the design
    LogicClasses logicClasses = gatherLogicClasses(netlistp);
    if (v3Global.opt.stats()) {
        V3Stats::statsStage("sched-gather");
        addSizeStat("size of class: static", logicClasses.m_static);
        addSizeStat("size of class: initial arm", logicClasses.m_initialArm);
        addSizeStat("size of class: initial", logicClasses.m_initial);
        addSizeStat("size of class: initial Reactive", logicClasses.m_initialReactive);
        addSizeStat("size of class: final", logicClasses.m_final);
    }

    // Step 2. Schedule static, initial and final logic classes in source order
    AstCFunc* const staticp = createStatic(netlistp, logicClasses);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-static");

    AstCFunc* const initialArmp = createInitialArm(netlistp, logicClasses);
    createInitial(netlistp, logicClasses);
    AstCFunc* const initialReactivep = createInitialReactive(netlistp, logicClasses);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-initial");

    createFinal(netlistp, logicClasses);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-final");

    // Step 3: Break combinational cycles by introducing hybrid logic
    // Note: breakCycles also removes corresponding logic from logicClasses.m_comb;
    logicClasses.m_hybrid = breakCycles(netlistp, logicClasses.m_comb);
    if (v3Global.opt.stats()) {
        addSizeStat("size of class: clocked", logicClasses.m_clocked);
        addSizeStat("size of class: combinational", logicClasses.m_comb);
        addSizeStat("size of class: hybrid", logicClasses.m_hybrid);
        V3Stats::statsStage("sched-break-cycles");
    }

    // We pass around a single SenExprBuilder instance, as we only need one set of 'prev' variables
    // for edge/change detection in sensitivity expressions, which this keeps track of.
    AstTopScope* const topScopep = netlistp->topScopep();
    AstScope* const scopeTopp = topScopep->scopep();
    AstVarScope* initialReactivePendingp = nullptr;
    if (initialReactivep) {
        initialReactivePendingp = scopeTopp->createTemp("__VinitialReactivePending", 1);
        initialReactivePendingp->varp()->isInternal(true);
        staticp->addStmtsp(util::setVar(initialReactivePendingp, 1));
    }
    SenExprBuilder senExprBuilder{scopeTopp};

    // Step 4: Create 'settle' region that restores the combinational invariant
    createSettle(netlistp, staticp, senExprBuilder, logicClasses);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-settle");

    // Step 5: Partition the clocked and combinational (including hybrid) logic into pre/act/nba.
    // All clocks (signals referenced in an AstSenTree) generated via a blocking assignment
    // (including combinationally generated signals) are computed within the act region.
    LogicRegions logicRegions
        = partition(logicClasses.m_clocked, logicClasses.m_comb, logicClasses.m_hybrid);
    logicRegions.m_obs = logicClasses.m_observed;
    logicRegions.m_react = logicClasses.m_reactive;
    if (v3Global.opt.stats()) {
        addSizeStat("size of region: Active Pre", logicRegions.m_pre);
        addSizeStat("size of region: Active", logicRegions.m_act);
        addSizeStat("size of region: NBA", logicRegions.m_nba);
        addSizeStat("size of region: Observed", logicRegions.m_obs);
        addSizeStat("size of region: Reactive", logicRegions.m_react);
        V3Stats::statsStage("sched-partition");
    }

    // Step 6: Replicate combinational logic
    LogicReplicas logicReplicas = replicateLogic(logicRegions);
    if (v3Global.opt.stats()) {
        addSizeStat("size of replicated logic: Input", logicReplicas.m_ico);
        addSizeStat("size of replicated logic: Active", logicReplicas.m_act);
        addSizeStat("size of replicated logic: NBA", logicReplicas.m_nba);
        addSizeStat("size of replicated logic: Observed", logicReplicas.m_obs);
        addSizeStat("size of replicated logic: Reactive", logicReplicas.m_react);
        V3Stats::statsStage("sched-replicate");
    }

    // Step 7: Create input combinational logic loop
    std::vector<AstNode*> icoWriterRoots{netlistp};
    {
        std::unordered_set<AstNode*> seenRoots{netlistp};
        for (const LogicByScope* const lbsp :
             {&logicRegions.m_pre, &logicRegions.m_act, &logicRegions.m_nba, &logicRegions.m_obs,
              &logicRegions.m_react, &logicReplicas.m_act, &logicReplicas.m_nba,
              &logicReplicas.m_obs, &logicReplicas.m_react, &timingKit.m_lbs,
              &logicClasses.m_postponed}) {
            for (const auto& entry : *lbsp) {
                if (seenRoots.emplace(entry.second).second) icoWriterRoots.push_back(entry.second);
            }
        }
    }
    AstNode* const icoLoopp = createInputCombLoop(
        netlistp, staticp, senExprBuilder, logicReplicas.m_ico, virtIfaceTriggers, icoWriterRoots);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-create-ico");

    // Step 8: Create the triggers
    AstVarScope* const dpiExportTriggerVscp = netlistp->dpiExportTriggerp();
    netlistp->dpiExportTriggerp(nullptr);  // Finished with this here

    const VirtIfaceTriggers referencedVirtIfaceTriggers = virtIfaceTriggers.referencedBy(
        {&logicRegions.m_pre, &logicRegions.m_act, &logicRegions.m_nba, &logicRegions.m_obs,
         &logicRegions.m_react, &logicReplicas.m_act, &logicReplicas.m_nba, &logicReplicas.m_obs,
         &logicReplicas.m_react, &timingKit.m_lbs},
        "act");

    ValueChangeCoverage valueChangeCoverage;
    std::set<const AstVarScope*> valueChangeCoveredVscps;
    for (const auto& entry : referencedVirtIfaceTriggers.m_triggers) {
        if (valueChangeCoverage.covers(entry.m_vscp->dtypep())) {
            valueChangeCoveredVscps.emplace(entry.m_vscp);
        }
    }
    V3Stats::addStat("Scheduling, 'act' complete value-change storage domains",
                     valueChangeCoveredVscps.size());
    V3Stats::addStat("Scheduling, 'act' value-change handles retaining timing domains",
                     referencedVirtIfaceTriggers.m_triggers.size()
                         - valueChangeCoveredVscps.size());

    const std::vector<AstVarScope*> coroutineValueVscps = findCoroutineModuleValues(
        {&logicRegions.m_pre, &logicRegions.m_act, &logicRegions.m_nba, &logicRegions.m_obs,
         &logicRegions.m_react, &logicReplicas.m_act, &logicReplicas.m_nba, &logicReplicas.m_obs,
         &logicReplicas.m_react},
        valueChangeCoverage, valueChangeCoveredVscps);
    for (AstVarScope* const vscp : coroutineValueVscps) valueChangeCoveredVscps.emplace(vscp);
    V3Stats::addStat("Scheduling, 'act' coroutine module value-change domains",
                     coroutineValueVscps.size());

    // We may have an extra trigger for variable updated in DPI exports
    TriggerKit::ExtraTriggers extraTriggers;
    const uint32_t dpiExportTriggerIndex = dpiExportTriggerVscp
                                               ? extraTriggers.allocate("DPI export trigger")
                                               : std::numeric_limits<uint32_t>::max();
    const uint32_t firstVifTriggerIndex = extraTriggers.size();
    for (const auto& entry : referencedVirtIfaceTriggers.m_triggers) {
        extraTriggers.allocate("virtual interface member: " + entry.m_ifacep->name() + "."
                               + entry.m_memberp->name());
    }

    const uint32_t firstCoroutineValueIndex = extraTriggers.size();
    for (size_t index = 0; index < coroutineValueVscps.size(); ++index) {
        extraTriggers.allocate("coroutine-written value #" + std::to_string(index));
    }

    const auto& preTreeps = getSenTreesUsedBy({&logicRegions.m_pre});
    const auto& staticSenTreeps = getSenTreesUsedBy({&logicRegions.m_act,  //
                                                     &logicRegions.m_nba,  //
                                                     &logicRegions.m_obs,  //
                                                     &logicRegions.m_react});
    auto senTreeps = staticSenTreeps;
    const auto& timingSenTreeps = getSenTreesUsedBy({&timingKit.m_lbs});
    senTreeps.insert(senTreeps.end(), timingSenTreeps.begin(), timingSenTreeps.end());
    auto allStaticSenTreeps = staticSenTreeps;
    allStaticSenTreeps.insert(allStaticSenTreeps.end(), preTreeps.begin(), preTreeps.end());
    const TriggerKit::SenItemSchedulerMap timingOnlySchedulers
        = getTimingOnlySchedulers(allStaticSenTreeps, timingKit.m_lbs);
    const TriggerKit trigKit = TriggerKit::create(netlistp, staticp, senExprBuilder, preTreeps,
                                                  senTreeps, timingOnlySchedulers, "act",
                                                  extraTriggers, false, v3Global.usesTiming());

    // Add post updates from the timing kit
    if (timingKit.m_postUpdates) trigKit.compBasep()->addStmtsp(timingKit.m_postUpdates);

    if (dpiExportTriggerVscp) {
        trigKit.addExtraTriggerAssignment(dpiExportTriggerVscp, dpiExportTriggerIndex);
    }
    AstCFunc* const postResumeValueFuncp
        = valueChangeCoveredVscps.empty()
              ? nullptr
              : util::makeTopFunction(netlistp, "_eval_triggers_post_resume", false);
    std::vector<AstAssign*> moduleSamples;
    std::vector<AstAssign*> modulePostSamples;
    const bool shareVifSamples = v3Global.opt.fTriggerDirty();
    addVirtIfaceTriggerAssignments(
        netlistp, staticp, referencedVirtIfaceTriggers, firstVifTriggerIndex, trigKit, true,
        postResumeValueFuncp, &valueChangeCoveredVscps, shareVifSamples ? &moduleSamples : nullptr,
        shareVifSamples ? &modulePostSamples : nullptr);
    for (size_t index = 0; index < coroutineValueVscps.size(); ++index) {
        trigKit.addValueChangeTriggerAssignment(netlistp, staticp, coroutineValueVscps[index],
                                                firstCoroutineValueIndex
                                                    + static_cast<uint32_t>(index));
        normalizeRealValueTrigger(trigKit, coroutineValueVscps[index]);
        moduleSamples.push_back(VN_AS(trigKit.compBasep()->stmtsp(), Assign));
        modulePostSamples.push_back(addPostResumeValueAssignment(trigKit, postResumeValueFuncp));
    }
    std::vector<AstNode*> writerRoots{netlistp};
    {
        std::unordered_set<AstNode*> seenRoots{netlistp};
        for (const LogicByScope* const lbsp :
             {&logicRegions.m_pre, &logicRegions.m_act, &logicRegions.m_nba, &logicRegions.m_obs,
              &logicRegions.m_react, &logicReplicas.m_act, &logicReplicas.m_nba,
              &logicReplicas.m_obs, &logicReplicas.m_react, &timingKit.m_lbs,
              &logicClasses.m_postponed}) {
            for (const auto& entry : *lbsp) {
                if (seenRoots.emplace(entry.second).second) writerRoots.push_back(entry.second);
            }
        }
    }
    if (!moduleSamples.empty()) {
        shareModuleValueTriggers(netlistp, trigKit.compBasep(), postResumeValueFuncp,
                                 trigKit.vscp(), moduleSamples, modulePostSamples, staticp,
                                 writerRoots);
    }
    trackSenseWords(trigKit, staticp, writerRoots);
    if (postResumeValueFuncp) util::splitCheck(postResumeValueFuncp);
    util::splitCheck(trigKit.compBasep());
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-create-triggers");

    // Note: Experiments so far show that running the Act (or Ico) regions on
    // multiple threads is always a net loss, so only use multi-threading for
    // NBA for now. This can be revised if evidence is available that it would
    // be beneficial

    // Step 9: Create the 'act' region evaluation function

    // Remap sensitivities of the input logic to the triggers
    remapSensitivities(logicRegions.m_pre, trigKit.mapPre());
    remapSensitivities(logicRegions.m_act, trigKit.mapVec());
    remapSensitivities(logicReplicas.m_act, trigKit.mapVec());
    remapSensitivities(timingKit.m_lbs, trigKit.mapVec());
    timingKit.createRegistry(netlistp, staticp, trigKit.vscp());
    const TimingKit::RemappedDomains actTimingDomains = timingKit.remapDomains(trigKit.mapVec());

    // Create the inverse map from trigger ref AstSenTree to original AstSenTree
    V3Order::TrigToSenMap trigToSenAct;
    invertAndMergeSenTreeMap(trigToSenAct, trigKit.mapPre());
    invertAndMergeSenTreeMap(trigToSenAct, trigKit.mapVec());

    // The DPI Export trigger AstSenTree
    AstSenTree* const dpiExportTriggeredAct
        = dpiExportTriggerVscp
              ? trigKit.newExtraTriggerSenTree(trigKit.vscp(), dpiExportTriggerIndex)
              : nullptr;

    const auto& vifVscpToSensAct = referencedVirtIfaceTriggers.makeVscpToSensMap(
        trigKit, firstVifTriggerIndex, trigKit.vscp());

    const auto coroutineValueDomainsAct = makeCoroutineValueDomains(
        coroutineValueVscps, trigKit, firstCoroutineValueIndex, trigKit.vscp());
    const IfaceMemberDomains memberDomainsAct
        = makeIfaceMemberDomains(vifVscpToSensAct, referencedVirtIfaceTriggers);
    AstCFunc* const actFuncp = V3Order::order(
        netlistp, {&logicRegions.m_pre, &logicRegions.m_act, &logicReplicas.m_act}, trigToSenAct,
        "act", false, false,
        [&](const AstVarScope* vscp, std::vector<AstSenTree*>& out) {
            // Complete value-storage comparisons cover every coroutine write.
            // Retain object mutation, event and opaque-storage timing domains.
            if (!valueChangeCoveredVscps.count(vscp)) { out = actTimingDomains.get(vscp); }
            const auto valueIt = coroutineValueDomainsAct.find(vscp);
            if (valueIt != coroutineValueDomainsAct.end()) out.push_back(valueIt->second);
            if (vscp->varp()->isWrittenByDpi()) out.push_back(dpiExportTriggeredAct);
            if (vscp->varp()->sensIfacep() || vscp->varp()->isVirtIface()) {
                const auto& ifaceTriggered = findTriggeredIface(vscp, vifVscpToSensAct);
                out.insert(out.end(), ifaceTriggered.begin(), ifaceTriggered.end());
            }
        },
        [&](const V3Order::VirtIfaceMemberReads& reads, std::vector<AstSenTree*>& out) {
            addIfaceMemberDomains(reads, memberDomainsAct, out);
        });
    util::splitCheck(actFuncp);
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-create-act");

    const EvalKit actKit{trigKit.vscp(), actFuncp};

    // Orders a region's logic and creates the region eval function
    const auto order = [&](const std::string& name,
                           const std::vector<V3Sched::LogicByScope*>& logic) -> EvalKit {
        UINFO(2, "Scheduling " << name << " #logic = " << logic.size());
        AstVarScope* const trigVscp = trigKit.newTrigVec(name);
        const auto trigMap = cloneMapWithNewTriggerReferences(trigKit.mapVec(), trigVscp);
        // Remap sensitivities of the input logic to the triggers
        for (LogicByScope* lbs : logic) remapSensitivities(*lbs, trigMap);

        // Create the inverse map from trigger ref AstSenTree to original AstSenTree
        V3Order::TrigToSenMap trigToSen;
        invertAndMergeSenTreeMap(trigToSen, trigMap);

        AstSenTree* const dpiExportTriggered
            = dpiExportTriggerVscp
                  ? trigKit.newExtraTriggerSenTree(trigVscp, dpiExportTriggerIndex)
                  : nullptr;
        const auto& vifVscpToSens = referencedVirtIfaceTriggers.makeVscpToSensMap(
            trigKit, firstVifTriggerIndex, trigVscp);

        const auto coroutineValueDomains = makeCoroutineValueDomains(
            coroutineValueVscps, trigKit, firstCoroutineValueIndex, trigVscp);
        const IfaceMemberDomains memberDomains
            = makeIfaceMemberDomains(vifVscpToSens, referencedVirtIfaceTriggers);
        const auto& timingDomains = timingKit.remapDomains(trigMap);
        AstCFunc* const funcp = V3Order::order(
            netlistp, logic, trigToSen, name, name == "nba" && v3Global.opt.mtasks(), false,
            [&](const AstVarScope* vscp, std::vector<AstSenTree*>& out) {
                // Complete value-storage comparisons cover every coroutine write.
                // Retain object mutation, event and opaque-storage timing domains.
                if (!valueChangeCoveredVscps.count(vscp)) { out = timingDomains.get(vscp); }
                const auto valueIt = coroutineValueDomains.find(vscp);
                if (valueIt != coroutineValueDomains.end()) out.push_back(valueIt->second);
                if (vscp->varp()->isWrittenByDpi()) out.push_back(dpiExportTriggered);
                if (vscp->varp()->sensIfacep() || vscp->varp()->isVirtIface()) {
                    const auto& ifaceTriggered = findTriggeredIface(vscp, vifVscpToSens);
                    out.insert(out.end(), ifaceTriggered.begin(), ifaceTriggered.end());
                }
            },
            [&](const V3Order::VirtIfaceMemberReads& reads, std::vector<AstSenTree*>& out) {
                addIfaceMemberDomains(reads, memberDomains, out);
            });

        return {trigVscp, funcp};
    };

    // Step 10: Create the 'nba' region evaluation function
    const EvalKit nbaKit = order("nba", {&logicRegions.m_nba, &logicReplicas.m_nba});
    util::splitCheck(nbaKit.m_funcp);
    netlistp->evalNbap(nbaKit.m_funcp);  // Remember for V3LifePost
    if (v3Global.opt.stats()) V3Stats::statsStage("sched-create-nba");

    // Orders a region's logic and creates the region eval function (only if there is any logic in
    // the region)
    const auto orderIfNonEmpty
        = [&](const std::string& name, const std::vector<LogicByScope*>& logic) -> EvalKit {
        if (logic[0]->empty())
            return {};  // if region is empty, replica is supposed to be empty as well
        const auto& kit = order(name, logic);
        if (v3Global.opt.stats()) V3Stats::statsStage("sched-create-" + name);
        return kit;
    };

    // Step 11: Create the 'obs' region evaluation function
    const EvalKit obsKit = orderIfNonEmpty("obs", {&logicRegions.m_obs, &logicReplicas.m_obs});

    // Step 12: Create the 're' region evaluation function
    const EvalKit reactKit
        = orderIfNonEmpty("react", {&logicRegions.m_react, &logicReplicas.m_react});

    // Step 13: Create the 'postponed' region evaluation function
    auto* const postponedFuncp = createPostponed(netlistp, logicClasses);

    // Step 14: Bolt it all together to create the '_eval' function
    createEval(netlistp, icoLoopp, trigKit, actKit, nbaKit, obsKit, reactKit,
               netlistp->processSchedulerp(), netlistp->observedSchedulerp(),
               netlistp->reactiveSchedulerp(), initialReactivep, initialReactivePendingp,
               postponedFuncp, postResumeValueFuncp, timingKit);
    netlistp->processSchedulerp(nullptr);  // References are now embedded in generated eval logic
    netlistp->observedSchedulerp(nullptr);  // References are now embedded in generated eval logic
    netlistp->reactiveSchedulerp(nullptr);  // References are now embedded in generated eval logic

    // Step 15: Add neccessary evaluation before awaits
    if (AstCCall* const readyp = timingKit.createReady(netlistp)) {
        // Static always processes have now registered their implicit event controls. Deliver only
        // the user-visible X transition snapshot here; the broader initialization trigger vector
        // is an internal scheduling aid and remains preserved in the accumulator for V3Order.
        if (AstNodeStmt* const timingInitialsp = trigKit.timingInitialsp()) {
            initialArmp->addStmtsp(timingInitialsp);
            initialArmp->addStmtsp(readyp->makeStmt());
        }
        const std::vector<AstCMethodHard*> coveredReadyCalls
            = beforeTrigVisitor(netlistp, senExprBuilder, trigKit);
        timingKit.finalizeRegistry(netlistp, coveredReadyCalls);
    } else {
        // beforeTrigVisitor clears Sentree pointers in AstCAwaits (as these sentrees will get
        // deleted later) if there was no need to call it, SenTrees have to be cleaned manually
        netlistp->foreach([](AstCAwait* const cAwaitp) { cAwaitp->clearSentreep(); });
    }
    if (AstVarScope* const trigAccp = trigKit.vscAccp()) {
        // Copy trigger vector to accumulator at the end of static initialziation so,
        // triggers fired during initialization persist to the first resume.
        const AstUnpackArrayDType* const trigAccDTypep
            = VN_AS(trigAccp->dtypep(), UnpackArrayDType);
        UASSERT_OBJ(
            trigAccDTypep->right() == 0, trigAccp,
            "Expected that trigger vector and accumulator start elements enumeration from 0");
        UASSERT_OBJ(trigAccDTypep->left() >= 0, trigAccp,
                    "Expected that trigger vector and accumulator has no negative indexes");
        FileLine* const flp = trigAccp->fileline();
        AstVarScope* const vscp = netlistp->topScopep()->scopep()->createTemp("__Vi", 32);
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(
            new AstAssign{flp,
                          new AstArraySel{flp, new AstVarRef{flp, trigAccp, VAccess::WRITE},
                                          new AstVarRef{flp, vscp, VAccess::READ}},
                          new AstArraySel{flp, new AstVarRef{flp, actKit.m_vscp, VAccess::READ},
                                          new AstVarRef{flp, vscp, VAccess::READ}}});
        loopp->addStmtsp(util::incrementVar(vscp));
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            new AstLte{flp, new AstVarRef{flp, vscp, VAccess::READ},
                       new AstConst{flp, AstConst::WidthedValue{}, 32,
                                    static_cast<uint32_t>(trigAccDTypep->left())}}});
        staticp->addStmtsp(loopp);
    }

    // Step 16: Clean up
    netlistp->clearStlFirstIterationp();

    // Haven't split static initializer yet
    util::splitCheck(staticp);

    // Dump
    V3Global::dumpCheckGlobalTree("sched", 0, dumpTreeEitherLevel() >= 3);
}

}  // namespace V3Sched
