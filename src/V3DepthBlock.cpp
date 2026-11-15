// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Split deep blocks and wide function regions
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
// V3DepthBlock's Transformations:
//
// Each module:
//      For each deep block, create cfunc including that block.
//      After common-function merging, move wide non-suspending regions out of functions.
//      Capture outer automatic variables by reference and preserve suspension.
//      Keep function returns and loop exits inside their original control scope.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3DepthBlock.h"

#include "V3EmitCBase.h"
#include "V3Stats.h"

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

static constexpr int CONTROL_FUNC_RETURN = 1;
static constexpr int CONTROL_AWAIT = 2;
static constexpr int CONTROL_FINISH = 4;
static constexpr int CONTROL_LOOP_EXIT = 8;
static constexpr int CONTROL_NONLOCAL = CONTROL_FUNC_RETURN | CONTROL_LOOP_EXIT;
static constexpr int ORDINARY_SPLIT_MIN_CHUNKS = 4;

using SingleExitTargets = std::unordered_map<const AstNode*, AstJumpBlock*>;

// Match the local-process allocation rule in EmitCFuncVisitor. An unreachable method can
// lack a process argument while calling a method that needs one through other live callers.
// Capture this before extraction so helpers retain the caller's process and its lifetime.
static bool hasProcessContext(const AstCFunc* funcp) {
    return funcp->needProcess() || funcp->exists([](const AstNodeCCall* callp) {
        return callp->funcp()->needProcess()
               && (callp->funcp()->isCoroutine() == VN_IS(callp->backp(), CAwait));
    });
}

class LegacyDepthBlockVisitor final : public VNVisitor {
    // AstNode::user1(): Subtree control flow, using CONTROL_* flags.
    const VNUser1InUse m_user1InUse;

    // STATE - for current visit position (use VL_RESTORER)
    const AstNodeModule* m_modp = nullptr;  // Current module
    const AstCFunc* m_cfuncp = nullptr;  // Current function
    bool m_hasProcess = false;  // Caller supplies or allocates a process
    int m_depth = 0;  // How deep in an expression
    int m_deepNum = 0;  // How many functions made
    bool m_inJumpBlock = false;  // Already below the outer jump scope of this coroutine

    AstCFunc* createDeepFunc(AstNodeStmt* nodep) {
        VNRelinker relinkHandle;
        nodep->unlinkFrBack(&relinkHandle);
        AstScope* const scopep = m_cfuncp->scopep();
        const string name = m_cfuncp->name() + "__deep" + cvtToStr(++m_deepNum);
        AstCFunc* const funcp = new AstCFunc{nodep->fileline(), name, scopep};
        funcp->slow(m_cfuncp->slow());
        funcp->isStatic(m_cfuncp->isStatic());
        funcp->isLoose(m_cfuncp->isLoose());
        funcp->declPrivate(m_cfuncp->declPrivate());
        if (m_hasProcess) funcp->setNeedProcess();
        if (nodep->user1() & CONTROL_AWAIT) {
            UASSERT_OBJ(m_cfuncp->isCoroutine(), nodep, "Await outside a coroutine");
            funcp->rtnType("VlCoroutine");
        }
        funcp->addStmtsp(nodep);
        scopep->addBlocksp(funcp);
        AstCCall* const callp = new AstCCall{nodep->fileline(), funcp};
        callp->dtypeSetVoid();
        if (VN_IS(m_modp, Class)) {
            funcp->argTypes(EmitCUtil::symClassVar());
            callp->argTypes("vlSymsp");
        }
        std::set<const AstVar*> localVars;
        nodep->foreach([&localVars](const AstVar* varp) { localVars.emplace(varp); });
        std::map<const AstVar*, AstVar*> argVars;
        std::map<const AstVar*, AstVarScope*> argVscps;
        nodep->foreach([&](AstVarRef* refp) {
            AstVar* const varp = refp->varp();
            if (!varp->isFuncLocal() || localVars.count(varp)) return;
            auto it = argVars.find(varp);
            if (it == argVars.end()) {
                AstVar* const clonep
                    = new AstVar{varp->fileline(), VVarType::BLOCKTEMP, varp->name(), varp};
                const bool readOnly = varp->isConstRef() || varp->isConst();
                clonep->direction(readOnly ? VDirection::CONSTREF : VDirection::REF);
                clonep->funcLocal(true);
                funcp->addArgsp(clonep);
                it = argVars.emplace(varp, clonep).first;
                AstVarScope* const vscp = new AstVarScope{clonep->fileline(), scopep, clonep};
                scopep->addVarsp(vscp);
                argVscps.emplace(varp, vscp);
                callp->addArgsp(new AstVarRef{refp->fileline(), refp->varScopep(),
                                              readOnly ? VAccess::READ : VAccess::READWRITE});
            }
            refp->varp(it->second);
            refp->varScopep(argVscps.at(varp));
        });
        UINFO(6, "      New " << callp);
        AstNodeStmt* callStmtp = nullptr;
        if (funcp->isCoroutine()) {
            AstCAwait* const awaitp = new AstCAwait{nodep->fileline(), callp};
            awaitp->user1(CONTROL_AWAIT);
            callStmtp = awaitp;
        } else {
            callStmtp = callp->makeStmt();
        }
        if (nodep->user1() & CONTROL_FINISH)
            callStmtp->addNext(new AstFinishCheck{nodep->fileline()});
        relinkHandle.relink(callStmtp);
        return funcp;
    }

    void visit(AstNodeModule* nodep) override {
        UINFO(4, " MOD   " << nodep);
        VL_RESTORER(m_modp);
        m_modp = nodep;
        m_deepNum = 0;
        iterateChildren(nodep);
    }
    void visit(AstCFunc* nodep) override {
        VL_RESTORER(m_depth);
        VL_RESTORER(m_cfuncp);
        VL_RESTORER(m_hasProcess);
        VL_RESTORER(m_inJumpBlock);
        m_depth = 0;
        m_cfuncp = nodep;
        m_hasProcess = hasProcessContext(nodep);
        m_inJumpBlock = false;
        iterateChildren(nodep);
    }
    void visit(AstStmtExpr*) override {}  // Stop recursion after introducing new function
    void visit(AstCAwait*) override {}  // Await expressions do not add C++ block nesting
    void visit(AstFinishCheck*) override {}  // Keep propagated finish checks at the call site
    // The outer jump block often wraps an entire coroutine containing a return.  Enter that scope
    // from a fresh depth root so safe nested regions can still be split.  Ordinary functions keep
    // the legacy jump boundary; traversing their return wrappers disrupts commoning across large
    // generated class libraries.  Nested jump blocks belong to break, continue, or disable scopes;
    // keep those as boundaries.  CONTROL_NONLOCAL below keeps every JumpGo together with its
    // target scope.
    void visit(AstJumpBlock* nodep) override {
        if (!m_cfuncp->isCoroutine() || m_inJumpBlock) return;
        VL_RESTORER(m_depth);
        VL_RESTORER(m_inJumpBlock);
        m_depth = 0;
        m_inJumpBlock = true;
        iterateChildren(nodep);
    }
    void visit(AstLoopTest*) override {}  // Keep a loop exit inside its loop
    void visit(AstNodeStmt* nodep) override {
        ++m_depth;
        if (m_depth > v3Global.opt.compLimitBlocks() && !(nodep->user1() & CONTROL_NONLOCAL)) {
            UINFO(4, "DeepBlocks " << m_depth << " " << nodep);
            const AstNode* const backp = nodep->backp();  // Only for debug
            UINFOTREE(9, backp, "", "pre ");
            AstCFunc* const funcp = createDeepFunc(nodep);
            iterate(funcp);
            UINFOTREE(9, backp, "", "post");
            UINFOTREE(9, funcp, "", "func");
        } else {
            iterateChildren(nodep);
        }
        --m_depth;
    }
    void visit(AstNodeExpr*) override {}  // Accelerate
    void visit(AstVar*) override {}  // Don't hit varrefs under vars
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit LegacyDepthBlockVisitor(AstNetlist* nodep);
};

class WideBlockControlVisitor final : public VNVisitor {
    // AstNode::user1(): Subtree control flow, using CONTROL_* flags.
    // AstNode::user2(): Subtree node count.
    int m_control = 0;
    int m_size = 0;
    std::unordered_set<AstNode*> m_exitTargets;
    SingleExitTargets* const m_singleExitTargetsp;

    void countOnly(AstNode* nodep) {
        const int outerSize = m_size;
        m_size = 1;
        iterateChildren(nodep);
        nodep->user2(m_size);
        m_size += outerSize;
    }

    void countNestedControl(AstNode* nodep) {
        const int outerControl = m_control;
        const int outerSize = m_size;
        auto outerExitTargets = std::move(m_exitTargets);
        m_exitTargets.clear();
        m_control = 0;
        m_size = 1;
        iterateChildren(nodep);
        // A return or loop exit inside an expression lambda is local to that lambda, not to the
        // enclosing CFunc.  Await and finish still constrain extraction of the outer region.
        const int nestedControl = m_control & ~CONTROL_NONLOCAL;
        nodep->user1(nestedControl);
        nodep->user2(m_size);
        m_control = outerControl | nestedControl;
        m_size += outerSize;
        m_exitTargets = std::move(outerExitTargets);
    }

    void visit(AstNode* nodep) override {
        const int outerControl = m_control;
        const int outerSize = m_size;
        auto outerExitTargets = std::move(m_exitTargets);
        m_exitTargets.clear();
        m_control = VN_IS(nodep, CReturn)  ? CONTROL_FUNC_RETURN
                    : VN_IS(nodep, CAwait) ? CONTROL_AWAIT
                                           : 0;
        m_size = 1;
        if (const AstJumpGo* const jumpGo = VN_CAST(nodep, JumpGo)) {
            m_exitTargets.emplace(jumpGo->blockp());
        } else if (const AstLoopTest* const loopTest = VN_CAST(nodep, LoopTest)) {
            m_exitTargets.emplace(loopTest->loopp());
        }
        if (VN_IS(nodep, Finish) || VN_IS(nodep, FinishCheck) || VN_IS(nodep, FinishFork))
            m_control |= CONTROL_FINISH;
        iterateChildren(nodep);
        // A jump is local when the moved subtree also contains its target.  Keep the flag on
        // descendants below that target, where extracting only the descendant would strand the
        // jump, but do not propagate it above the matching structured control node.
        if (VN_IS(nodep, JumpBlock) || VN_IS(nodep, Loop)) m_exitTargets.erase(nodep);
        m_control &= ~CONTROL_LOOP_EXIT;
        if (!m_exitTargets.empty()) m_control |= CONTROL_LOOP_EXIT;
        if (m_singleExitTargetsp && m_exitTargets.size() == 1) {
            if (AstJumpBlock* const targetp = VN_CAST(*m_exitTargets.begin(), JumpBlock)) {
                m_singleExitTargetsp->emplace(nodep, targetp);
            }
        }
        const int subtreeControl = m_control;
        nodep->user1(subtreeControl);
        nodep->user2(m_size);
        m_control = outerControl | subtreeControl;
        m_size += outerSize;
        m_exitTargets.insert(outerExitTargets.begin(), outerExitTargets.end());
    }
    void visit(AstExprStmt* nodep) override { countNestedControl(nodep); }
    void visit(AstWith* nodep) override { countNestedControl(nodep); }
    void visit(AstNodeExpr* nodep) override { countOnly(nodep); }
    void visit(AstVar* nodep) override { countOnly(nodep); }

public:
    explicit WideBlockControlVisitor(AstNode* nodep,
                                     SingleExitTargets* singleExitTargetsp = nullptr)
        : m_singleExitTargetsp{singleExitTargetsp} {
        iterate(nodep);
    }
};

class WideBlockExitVisitor final : public VNVisitor {
    AstJumpBlock* const m_targetp;
    AstJumpBlock* const m_helperExitp;
    AstVar* const m_flagp;
    SingleExitTargets& m_singleExitTargets;

    void visit(AstJumpGo* nodep) override {
        if (nodep->blockp() != m_targetp) return;
        FileLine* const flp = nodep->fileline();
        AstAssign* const assignp = new AstAssign{flp, new AstVarRef{flp, m_flagp, VAccess::WRITE},
                                                 new AstConst{flp, AstConst::BitTrue{}}};
        AstCLocalScope* const scopep = new AstCLocalScope{flp, assignp};
        scopep->addStmtsp(new AstJumpGo{flp, m_helperExitp});
        nodep->replaceWith(scopep);
        m_singleExitTargets.erase(nodep);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstExprStmt*) override {}  // Returns inside lambdas have their own scope
    void visit(AstWith*) override {}
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    WideBlockExitVisitor(AstNode* nodep, AstJumpBlock* targetp, AstJumpBlock* helperExitp,
                         AstVar* flagp, SingleExitTargets& singleExitTargets)
        : m_targetp{targetp}
        , m_helperExitp{helperExitp}
        , m_flagp{flagp}
        , m_singleExitTargets{singleExitTargets} {
        iterate(nodep);
    }
};

LegacyDepthBlockVisitor::LegacyDepthBlockVisitor(AstNetlist* nodep) {
    WideBlockControlVisitor{nodep};
    iterate(nodep);
}

class WideBlockVisitor final : public VNVisitor {
    // NODE STATE
    // AstNode::user1(): Control-flow flags from WideBlockControlVisitor.
    const VNUser1InUse m_user1InUse;
    // AstNode::user2(): Subtree node count from WideBlockControlVisitor.
    const VNUser2InUse m_user2InUse;

    // STATE - for current visit position (use VL_RESTORER)
    AstNodeModule* m_modp = nullptr;  // Current module
    const AstCFunc* m_cfuncp = nullptr;  // Current function
    bool m_hasProcess = false;  // Caller supplies or allocates a process
    int m_depth = 0;  // How deep in an expression
    int m_wideNum = 0;  // How many functions made
    std::unordered_set<const AstCFunc*> m_wideFuncps;  // Wide helpers already processed
    SingleExitTargets m_singleExitTargets;
    VDouble0 m_statWideRegions;
    VDouble0 m_statExitRegions;

    // METHODS

    AstCFunc* createWideFunc(AstNodeStmt* nodep, AstJumpBlock* exitTargetp = nullptr) {
        VNRelinker relinkHandle;
        nodep->unlinkFrBack(&relinkHandle);
        AstScope* const scopep = m_cfuncp->scopep();
        const string name = m_cfuncp->name() + "__wide" + cvtToStr(++m_wideNum);
        AstVar* exitFlagp = nullptr;
        AstJumpBlock* helperExitp = nullptr;
        if (exitTargetp) {
            exitFlagp = new AstVar{nodep->fileline(), VVarType::BLOCKTEMP,
                                   "__VwideExit" + cvtToStr(m_wideNum), nodep->findBitDType()};
            exitFlagp->funcLocal(true);
            helperExitp = new AstJumpBlock{nodep->fileline(), nodep};
            WideBlockExitVisitor{nodep, exitTargetp, helperExitp, exitFlagp, m_singleExitTargets};
        }
        AstCFunc* const funcp = new AstCFunc{nodep->fileline(), name, scopep};
        funcp->slow(m_cfuncp->slow());
        funcp->isStatic(m_cfuncp->isStatic());
        funcp->isLoose(m_cfuncp->isLoose());
        funcp->declPrivate(m_cfuncp->declPrivate());
        if (m_hasProcess) funcp->setNeedProcess();
        funcp->addStmtsp(helperExitp ? static_cast<AstNode*>(helperExitp) : nodep);
        m_modp->addStmtsp(funcp);
        AstCCall* const callp = new AstCCall{nodep->fileline(), funcp};
        callp->dtypeSetVoid();
        if (VN_IS(m_modp, Class)) {
            funcp->argTypes(EmitCUtil::symClassVar());
            callp->argTypes("vlSymsp");
        }
        // The helper cannot see automatic storage belonging to its caller. Capture only
        // referenced arguments/locals declared outside the moved subtree, by reference, so
        // writes (including function results) remain visible to the caller. First-use order
        // makes the generated argument list deterministic.
        std::set<const AstVar*> localVars;
        nodep->foreach([&localVars](const AstVar* varp) { localVars.emplace(varp); });
        std::map<const AstVar*, AstVar*> argVars;
        nodep->foreach([&](AstVarRef* refp) {
            AstVar* const varp = refp->varp();
            if (!varp->isFuncLocal() || localVars.count(varp)) return;
            auto it = argVars.find(varp);
            if (it == argVars.end()) {
                AstVar* const clonep
                    = new AstVar{varp->fileline(), VVarType::BLOCKTEMP, varp->name(), varp};
                const bool readOnly = varp->isConstRef() || varp->isConst();
                clonep->direction(readOnly ? VDirection::CONSTREF : VDirection::REF);
                clonep->funcLocal(true);
                funcp->addArgsp(clonep);
                it = argVars.emplace(varp, clonep).first;
                callp->addArgsp(new AstVarRef{refp->fileline(), varp,
                                              readOnly ? VAccess::READ : VAccess::READWRITE});
            }
            refp->varp(it->second);
            refp->varScopep(nullptr);
        });
        if (funcp->isLoose() && !funcp->isStatic())
            callp->selfPointer(VSelfPointerText{VSelfPointerText::This{}});
        UINFO(6, "      New " << callp);
        AstNodeStmt* callStmtp = callp->makeStmt();
        if (exitFlagp) {
            FileLine* const flp = nodep->fileline();
            AstCLocalScope* const callScopep = new AstCLocalScope{flp, exitFlagp};
            callScopep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, exitFlagp, VAccess::WRITE},
                                                new AstConst{flp, AstConst::BitFalse{}}});
            callScopep->addStmtsp(callStmtp);
            callScopep->addStmtsp(new AstIf{flp, new AstVarRef{flp, exitFlagp, VAccess::READ},
                                            new AstJumpGo{flp, exitTargetp}});
            callStmtp = callScopep;
        }
        if (nodep->user1() & CONTROL_FINISH)
            callStmtp->addNext(new AstFinishCheck{nodep->fileline()});
        relinkHandle.relink(callStmtp);
        if (exitFlagp) WideBlockControlVisitor{callStmtp};
        // Done
        return funcp;
    }

    // Keep declarations in their original scope. Complete sibling statements may share a
    // helper when they all exit to the same enclosing jump block; report that exit through
    // a captured flag and perform the actual jump in the caller. Grouping is linear in the
    // statement count and respects the existing output-split-cfuncs size budget.
    void splitExitStatements(AstNode* firstp) {
        if (m_cfuncp->isCoroutine()) return;
        const int limit = v3Global.opt.outputSplitCFuncs();
        std::vector<AstNodeStmt*> group;
        AstJumpBlock* targetp = nullptr;
        int size = 0;
        const auto flush = [&]() {
            if (group.size() >= 2 && size >= limit / 2) {
                AstCLocalScope* const regionp
                    = new AstCLocalScope{group.front()->fileline(), nullptr};
                group.front()->addHereThisAsNext(regionp);
                int control = 0;
                for (AstNodeStmt* const stmtp : group) {
                    control |= stmtp->user1();
                    regionp->addStmtsp(stmtp->unlinkFrBack());
                }
                regionp->user1(control);
                regionp->user2(size);
                AstCFunc* const funcp = createWideFunc(regionp, targetp);
                m_wideFuncps.emplace(funcp);
                ++m_statWideRegions;
                ++m_statExitRegions;
            }
            group.clear();
            targetp = nullptr;
            size = 0;
        };
        for (AstNode* nodep = firstp; nodep;) {
            AstNode* const nextp = nodep->nextp();
            AstNodeStmt* const stmtp = VN_CAST(nodep, NodeStmt);
            const auto it = m_singleExitTargets.find(nodep);
            const bool eligible = stmtp && it != m_singleExitTargets.end()
                                  && !(nodep->user1() & (CONTROL_AWAIT | CONTROL_FUNC_RETURN))
                                  && nodep->user2() <= limit;
            if (!eligible || (targetp && targetp != it->second) || size + nodep->user2() > limit) {
                flush();
            }
            if (eligible) {
                targetp = it->second;
                group.push_back(stmtp);
                size += nodep->user2();
            }
            nodep = nextp;
        }
        flush();
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        UINFO(4, " MOD   " << nodep);
        VL_RESTORER(m_modp);
        m_modp = nodep;
        m_wideNum = 0;
        iterateChildren(nodep);
    }
    void visit(AstCFunc* nodep) override {
        // A wide helper is deliberately left as one ordinary C++ function.
        if (m_wideFuncps.count(nodep)) return;
        // V3Descope records hidden scope and callback context for internal tasks as raw C++
        // parameters.  A post-descope helper cannot discover or capture those parameters through
        // AstVarRef traversal, so moving any of their uses would leave undeclared __Vscopep or
        // callback names in the helper.  Internal tasks without raw context remain splittable.
        if (nodep->internalFTask() && !nodep->argTypes().empty()) return;
        const int splitLimit = v3Global.opt.outputSplitCFuncs();
        // Ordinary functions need enough work for several target-sized chunks before the helper
        // call overhead is worthwhile.  Coroutines are different: extracting even one wide
        // non-suspending region can substantially shrink their C++ state machine.
        if (!nodep->isCoroutine()
            && (splitLimit <= 0
                || static_cast<int64_t>(nodep->user2())
                       <= static_cast<int64_t>(ORDINARY_SPLIT_MIN_CHUNKS) * splitLimit)) {
            return;
        }
        // We recurse into this.
        VL_RESTORER(m_depth);
        VL_RESTORER(m_cfuncp);
        VL_RESTORER(m_hasProcess);
        m_depth = 0;
        m_cfuncp = nodep;
        m_hasProcess = hasProcessContext(nodep);
        iterateChildren(nodep);
    }
    void visit(AstStmtExpr*) override {}  // Stop recursion after introducing new function
    void visit(AstCAwait*) override {}  // Await expressions do not add C++ block nesting
    void visit(AstFinishCheck*) override {}  // Keep propagated finish checks at the call site
    void visit(AstJumpBlock* nodep) override {
        splitExitStatements(nodep->stmtsp());
        VL_RESTORER(m_depth);
        ++m_depth;
        iterateChildren(nodep);
    }
    void visit(AstCLocalScope* nodep) override {
        splitExitStatements(nodep->stmtsp());
        visit(static_cast<AstNodeStmt*>(nodep));
    }
    void visit(AstIf* nodep) override {
        splitExitStatements(nodep->thensp());
        splitExitStatements(nodep->elsesp());
        visit(static_cast<AstNodeStmt*>(nodep));
    }
    void visit(AstLoopTest*) override {}  // A loop exit must stay inside its loop
    void visit(AstNodeStmt* nodep) override {
        ++m_depth;
        const int splitLimit = v3Global.opt.outputSplitCFuncs();
        // Wide subtrees bound the amount of emitted C++ in one function.  Very large ordinary
        // functions can instead consist of many small, deeply nested branches (notably UVM field
        // automation); split those after V3Combine as well.  Doing the latter here preserves
        // commoning while still respecting --comp-limit-blocks.  Coroutines have already had
        // their safe deep regions handled by LegacyDepthBlockVisitor.
        const bool oversized = splitLimit > 0 && nodep->user2() > splitLimit;
        const bool deeplyNested
            = !m_cfuncp->isCoroutine() && m_depth > v3Global.opt.compLimitBlocks();
        const bool extractRegion = (oversized || deeplyNested)
                                   && !(nodep->user1() & (CONTROL_AWAIT | CONTROL_NONLOCAL));
        if (extractRegion) {
            UINFO(4, "WideBlock " << m_depth << " " << nodep);
            const AstNode* const backp = nodep->backp();  // Only for debug
            UINFOTREE(9, backp, "", "pre ");
            AstCFunc* const funcp = createWideFunc(nodep);
            ++m_statWideRegions;
            m_wideFuncps.emplace(funcp);
            UINFOTREE(9, backp, "", "post");
            UINFOTREE(9, funcp, "", "func");
        } else {
            iterateChildren(nodep);
        }
        --m_depth;
    }

    void visit(AstNodeExpr*) override {}  // Accelerate
    //--------------------
    void visit(AstVar*) override {}  // Don't hit varrefs under vars
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit WideBlockVisitor(AstNetlist* nodep) {
        WideBlockControlVisitor{nodep, &m_singleExitTargets};
        iterate(nodep);
    }
    ~WideBlockVisitor() override {
        V3Stats::addStat("Optimizations, Wide regions split", m_statWideRegions);
        V3Stats::addStat("Optimizations, Wide exit regions split", m_statExitRegions);
    }
};

//######################################################################
// DepthBlock class functions

void V3DepthBlock::depthBlockAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { LegacyDepthBlockVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("deepblock", 0, dumpTreeEitherLevel() >= 3);
}

void V3DepthBlock::wideBlockAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { WideBlockVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("wideblock", 0, dumpTreeEitherLevel() >= 3);
}
