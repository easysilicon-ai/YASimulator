// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Builder for sensitivity checking expressions.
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

#ifndef VERILATOR_V3SENEXPRBUILDER_H_
#define VERILATOR_V3SENEXPRBUILDER_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Ast.h"
#include "V3UniqueNames.h"

//######################################################################
// SenExprBuilder constructs the expressions used to compute if an
// AstSenTree have triggered

class SenExprBuilder final {
public:
    // TYPES
    struct Results final {
        std::vector<AstNodeStmt*> m_inits;  // Initialization statements for previous values
        std::vector<AstNodeStmt*> m_preUpdates;  // Pre update assignments
        std::vector<const AstNodeExpr*> m_preUpdateSources;  // Sensitivities for pre updates
        std::vector<AstVarScope*> m_preUpdateKeys;  // Canonical snapshot keys for pre updates
        std::vector<AstNodeStmt*> m_postUpdates;  // Post update assignments
        std::vector<const AstNodeExpr*> m_postUpdateSources;  // Sensitivities for post updates
        std::vector<AstVarScope*> m_postUpdateKeys;  // Canonical snapshot keys for post updates
        // Every structurally equivalent source points at the same snapshot key.  Trigger
        // scheduling can therefore merge update gates by pointer identity without rehashing deep
        // sensitivity expressions.
        std::unordered_map<const AstNodeExpr*, AstVarScope*> m_preUpdateKeyBySource;
        std::unordered_map<const AstNodeExpr*, AstVarScope*> m_postUpdateKeyBySource;
        // Aliases of destructive post updates (for example event clearFired) that may need
        // to run once before entering a fresh dynamic wait loop.
        std::vector<AstNodeStmt*> m_destructivePostUpdates;
        // clearFired updates for statically captured event handles.  The global trigger builder
        // may replace these with dirty-group-local clears without changing dynamic waits.
        std::unordered_set<const AstNodeStmt*> m_staticEventClearUpdates;
        std::vector<AstVar*> m_vars;  // Created temporary variables
    };

private:
    // STATE
    AstScope* const m_scopep;  // The scope

    Results m_results;  // The builder result

    std::unordered_map<VNRef<AstNode>, AstVarScope*> m_prev;  // The 'previous value' signals
    std::unordered_map<VNRef<AstNode>, AstVarScope*> m_curr;  // The 'current value' signals
    // Event handles captured when static sensitivity lists are elaborated.  Assigning an event
    // variable later must not retarget an already elaborated always block.
    std::unordered_map<VNRef<AstNode>, AstVarScope*> m_eventCaptures;
    std::unordered_set<VNRef<AstNode>> m_hasPreUpdate;  // Whether the given sen expression already
                                                        // has an update statement in m_preUpdates
    std::unordered_set<VNRef<AstNode>> m_hasPostUpdate;  // Likewise for m_postUpdates

    V3UniqueNames m_currNames{"__Vtrigcurrexpr"};  // For generating unique current value
                                                   // signal names
    V3UniqueNames m_prevNames{"__Vtrigprevexpr"};  // Likewise for previous values

    static bool isSupportedDType(AstNodeDType* dtypep) {
        dtypep = dtypep->skipRefp();
        if (VN_IS(dtypep, BasicDType)) return true;
        if (VN_IS(dtypep, PackArrayDType)) return true;
        if (VN_IS(dtypep, UnpackArrayDType)) return isSupportedDType(dtypep->subDTypep());
        if (VN_IS(dtypep, NodeUOrStructDType)) return true;  // All are packed at the moment
        // Per IEEE, detects reference object pointer changes, not contents of the class changes
        if (VN_IS(dtypep, ClassRefDType)) return true;
        return false;
    }

    static bool isSimpleExpr(const AstNode* const exprp) {
        return exprp->forall([](const AstNode* const nodep) {
            return VN_IS(nodep, Const) || VN_IS(nodep, NodeVarRef) || VN_IS(nodep, Sel)
                   || VN_IS(nodep, NodeSel) || VN_IS(nodep, MemberSel)
                   || VN_IS(nodep, CMethodHard);
        });
    }

    // Build a short-circuiting guard for all class handles dereferenced by an expression.  Sort
    // inner handles before outer handles so a chain such as a.b.c checks a before evaluating a.b.
    // V3Cast has already wrapped member receivers in AstNullCheck; strip only the receiver's
    // outer wrapper because the guard itself is what makes that access safe.
    static AstNodeExpr* makeClassMemberGuard(FileLine* flp, const AstNodeExpr* exprp) {
        std::vector<const AstNodeExpr*> bases;
        exprp->foreach([&bases](const AstMemberSel* const mselp) {
            const AstNodeExpr* const fromp = mselp->fromp();
            if (fromp->dtypep() && VN_IS(fromp->dtypep()->skipRefp(), ClassRefDType)) {
                bases.push_back(fromp);
            }
        });
        const auto depth = [](const AstNodeExpr* const nodep) {
            size_t result = 0;
            nodep->foreach([&result](const AstMemberSel* const mselp) {
                const AstNodeExpr* const fromp = mselp->fromp();
                if (fromp->dtypep() && VN_IS(fromp->dtypep()->skipRefp(), ClassRefDType)) {
                    ++result;
                }
            });
            return result;
        };
        std::stable_sort(bases.begin(), bases.end(),
                         [&depth](const AstNodeExpr* const ap, const AstNodeExpr* const bp) {
                             return depth(ap) < depth(bp);
                         });

        AstNodeExpr* guardp = nullptr;
        for (const AstNodeExpr* basep : bases) {
            if (const AstNullCheck* const checkp = VN_CAST(basep, NullCheck)) {
                basep = checkp->lhsp();
            }
            AstNodeExpr* const nonNullp
                = new AstNeq{flp, const_cast<AstNodeExpr*>(basep)->cloneTree(false),
                             new AstConst{flp, AstConst::Null{}}};
            guardp = guardp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, guardp, nonNullp})
                            : nonNullp;
        }
        return guardp;
    }

    // METHODS
    AstVarScope* crateTemp(AstNodeExpr* exprp) {
        // For readability, use the scoped signal name if the trigger is a simple AstVarRef
        string name;
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            AstVarScope* const vscp = refp->varScopep();
            name = "__" + vscp->scopep()->nameDotless() + "__" + vscp->varp()->name();
            name = m_prevNames.get(name);
        } else {
            name = v3Global.opt.outputGroupsLibrary() > 0 ? m_prevNames.getStable(exprp)
                                                          : m_prevNames.get(exprp);
        }
        AstVarScope* const vscp = m_scopep->createTemp(name, exprp->dtypep());
        vscp->varp()->isInternal(true);
        m_results.m_vars.push_back(vscp->varp());
        return vscp;
    }

    static void markWritable(AstNodeExpr* nodep) {
        if (AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef)) {
            refp->access(VAccess::WRITE);
        } else if (AstMemberSel* const selp = VN_CAST(nodep, MemberSel)) {
            selp->access(VAccess::WRITE);
        } else if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            markWritable(selp->fromp());
        } else if (AstSel* const selp = VN_CAST(nodep, Sel)) {
            markWritable(selp->fromp());
        } else if (AstNodeSel* const selp = VN_CAST(nodep, NodeSel)) {
            markWritable(selp->fromp());
        } else if (AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard)) {
            markWritable(callp->fromp());
        } else {
            nodep->v3fatalSrc("Event clear target is not writable");
        }
    }

    // Helper to wrap a statement with a null check: if (baseRef != null) stmt
    AstNodeStmt* wrapStmtWithNullCheck(FileLine* flp, AstNodeStmt* stmtp,
                                       const AstNodeExpr* exprp) {
        AstNodeExpr* const guardp = makeClassMemberGuard(flp, exprp);
        return guardp ? static_cast<AstNodeStmt*>(new AstIf{flp, guardp, stmtp}) : stmtp;
    }

    // Helper to wrap a trigger expression with a null check if needed
    // Returns the expression wrapped in: (baseRef != null) ? expr : 0
    AstNodeExpr* wrapExprWithNullCheck(FileLine* flp, AstNodeExpr* exprp,
                                       const AstNodeExpr* guardExprp) {
        AstNodeExpr* const checkp = makeClassMemberGuard(flp, guardExprp);
        if (!checkp) return exprp;
        AstNodeExpr* const falsep = new AstConst{flp, AstConst::BitFalse{}};
        AstNodeExpr* const condp = new AstCond{flp, checkp, exprp, falsep};
        condp->dtypeSetBit();
        return condp;
    }

    AstNodeExpr* getCurr(AstNodeExpr* exprp) {
        // For simple expressions like varrefs or selects, just use them directly
        if (isSimpleExpr(exprp)) return exprp->cloneTree(false);

        // Create the 'current value' variable
        FileLine* const flp = exprp->fileline();
        auto result = m_curr.emplace(*exprp, nullptr);
        if (result.second) result.first->second = crateTemp(exprp);
        AstVarScope* const currp = result.first->second;
        m_results.m_preUpdateKeyBySource.emplace(exprp, currp);

        // Check if we need null guards for class member access
        // Add pre update if it does not exist yet in this round
        if (m_hasPreUpdate.emplace(*currp).second) {
            m_results.m_preUpdates.push_back(
                wrapStmtWithNullCheck(flp,
                                      new AstAssign{flp, new AstVarRef{flp, currp, VAccess::WRITE},
                                                    exprp->cloneTree(false)},
                                      exprp));
            m_results.m_preUpdateSources.push_back(exprp);
            m_results.m_preUpdateKeys.push_back(currp);
        }
        return new AstVarRef{flp, currp, VAccess::READ};
    }

    AstVarScope* getPrev(AstNodeExpr* exprp) {
        FileLine* const flp = exprp->fileline();
        const auto rdCurr = [this, exprp]() { return getCurr(exprp); };

        // Check if we need null guards for class member access
        AstNode* scopeExprp = exprp;
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) scopeExprp = refp->varScopep();
        // Create the 'previous value' variable
        const auto pair = m_prev.emplace(*scopeExprp, nullptr);
        if (pair.second) {
            AstVarScope* const prevp = crateTemp(exprp);
            pair.first->second = prevp;
            // Add the initializer init (guarded if class member access)
            AstAssign* const initp = new AstAssign{flp, new AstVarRef{flp, prevp, VAccess::WRITE},
                                                   exprp->cloneTree(false)};
            m_results.m_inits.push_back(wrapStmtWithNullCheck(flp, initp, exprp));
        }

        AstVarScope* const prevp = pair.first->second;
        m_results.m_postUpdateKeyBySource.emplace(exprp, prevp);

        const auto wrPrev = [=]() { return new AstVarRef{flp, prevp, VAccess::WRITE}; };

        // Add post update if it does not exist yet
        if (m_hasPostUpdate.emplace(*exprp).second) {
            AstNodeDType* const exprDtp = exprp->dtypep()->skipRefp();
            if (!isSupportedDType(exprDtp)) {
                exprp->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: Cannot detect changes on expression of complex type "
                        << exprDtp->prettyDTypeNameQ() << "\n"
                        << exprp->warnMore()
                        << "... May be caused by combinational cycles reported with UNOPTFLAT");
                return prevp;
            }
            if (VN_IS(exprDtp, UnpackArrayDType)) {
                AstCMethodHard* const cmhp
                    = new AstCMethodHard{flp, wrPrev(), VCMethod::UNPACKED_ASSIGN, rdCurr()};
                cmhp->dtypeSetVoid();
                m_results.m_postUpdates.push_back(
                    wrapStmtWithNullCheck(flp, cmhp->makeStmt(), exprp));
            } else {
                m_results.m_postUpdates.push_back(wrapStmtWithNullCheck(
                    flp, new AstAssign{flp, wrPrev(), rdCurr()}, exprp));
            }
            m_results.m_postUpdateSources.push_back(exprp);
            m_results.m_postUpdateKeys.push_back(prevp);
        }

        return prevp;
    }

    AstVarScope* getEventCapture(AstNodeExpr* exprp) {
        AstNode* scopeExprp = exprp;
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) scopeExprp = refp->varScopep();
        const auto pair = m_eventCaptures.emplace(*scopeExprp, nullptr);
        if (pair.second) {
            FileLine* const flp = exprp->fileline();
            AstVarScope* const capturep = crateTemp(exprp);
            pair.first->second = capturep;
            m_results.m_inits.push_back(
                wrapStmtWithNullCheck(flp,
                                      new AstAssign{flp,
                                                    new AstVarRef{flp, capturep, VAccess::WRITE},
                                                    exprp->cloneTree(false)},
                                      exprp));
        }
        return pair.first->second;
    }

    std::pair<AstNodeExpr*, bool> createTerm(const AstSenItem* senItemp) {
        FileLine* const flp = senItemp->fileline();
        AstNodeExpr* const senp = senItemp->sensp();

        // Check if the sensitivity expression involves accessing through a class reference
        // that may be null (e.g., DynScope handles created in fork blocks, or class member
        // virtual interfaces). If so, we need to guard against null pointer dereference.
        const auto currp = [this, senp]() { return getCurr(senp); };
        const auto prevp
            = [this, flp, senp]() { return new AstVarRef{flp, getPrev(senp), VAccess::READ}; };
        const auto lsb = [=](AstNodeExpr* opp) { return new AstSel{flp, opp, 0, 1}; };

        // Four-state expression handlers
        AstFourstateExpr* const fourstateExpr = VN_CAST(senp, FourstateExpr);
        auto currValp = [this, fourstateExpr]() { return getCurr(fourstateExpr->valuep()); };
        auto currXZp = [this, fourstateExpr]() { return getCurr(fourstateExpr->xzp()); };
        auto prevValp = [this, fourstateExpr, flp]() {
            return new AstVarRef{flp, getPrev(fourstateExpr->valuep()), VAccess::READ};
        };
        auto prevXZp = [this, fourstateExpr, flp]() {
            return new AstVarRef{flp, getPrev(fourstateExpr->xzp()), VAccess::READ};
        };

        // Compatibility for four-state signatures created before V3Fourstate lowering.
        if (senItemp->fourStateEdge() && senItemp->edgeType().anEdge()) {
            UASSERT_OBJ(senp->width() >= 2, senItemp,
                        "Four-state sensitivity signature is missing state bits");
            const auto currBit = [&](int bit) { return new AstSel{flp, currp(), bit, 1}; };
            const auto prevBit = [&](int bit) { return new AstSel{flp, prevp(), bit, 1}; };
            const auto posedgep = [&]() -> AstNodeExpr* {
                // IEEE edge table: 0->{X,Z,1}, and {X,Z}->1.
                return new AstOr{flp, new AstAnd{flp, prevBit(0), new AstNot{flp, currBit(0)}},
                                 new AstAnd{flp, new AstNot{flp, prevBit(1)}, currBit(1)}};
            };
            const auto negedgep = [&]() -> AstNodeExpr* {
                // IEEE edge table: 1->{X,Z,0}, and {X,Z}->0.
                return new AstOr{flp, new AstAnd{flp, prevBit(1), new AstNot{flp, currBit(1)}},
                                 new AstAnd{flp, new AstNot{flp, prevBit(0)}, currBit(0)}};
            };
            AstNodeExpr* edgep = nullptr;
            switch (senItemp->edgeType()) {
            case VEdgeType::ET_POSEDGE: edgep = posedgep(); break;
            case VEdgeType::ET_NEGEDGE: edgep = negedgep(); break;
            case VEdgeType::ET_BOTHEDGE: edgep = new AstOr{flp, posedgep(), negedgep()}; break;
            default: VL_UNREACHABLE;
            }
            return {wrapExprWithNullCheck(flp, edgep, senp), false};
        }

        // All event signals should be 1-bit at this point
        switch (senItemp->edgeType()) {
        case VEdgeType::ET_CHANGED:
        case VEdgeType::ET_HYBRID: {
            // Hybrid sensitivities are internal combinational scheduling constructs and must run
            // once to establish the initial combinational state.  Static always blocks preserve
            // Verilator's initial-edge behavior as well.  A dynamic value-change event control,
            // however, starts by waiting for a change and must not run at time zero.
            const bool fireAtInitialization
                = senItemp->edgeType() == VEdgeType::ET_HYBRID
                  || (senItemp->staticEvent()
                      && (fourstateExpr || senp->dtypep()->isFourstate()));
            if (fourstateExpr) {
                UASSERT_OBJ(!VN_IS(senp->dtypep()->skipRefp(), UnpackArrayDType), fourstateExpr,
                            "Unpacked arrays containing a four-state type are not supported");
                return {wrapExprWithNullCheck(
                            flp,
                            // Compare each rail as a boolean to avoid materializing wide
                            // XOR/OR temporaries. Bitwise OR retains evaluation of both rails.
                            new AstOr{flp, new AstNeq{flp, prevValp(), currValp()},
                                      new AstNeq{flp, prevXZp(), currXZp()}},
                            senp),
                        fireAtInitialization};
            }
            if (VN_IS(senp->dtypep()->skipRefp(), UnpackArrayDType)) {
                // operand order reversed to avoid calling neq() method on non-VlUnpacked type, see
                // issue #5125
                AstCMethodHard* const resultp
                    = new AstCMethodHard{flp, prevp(), VCMethod::UNPACKED_NEQ, currp()};
                resultp->dtypeSetBit();
                return {wrapExprWithNullCheck(flp, resultp, senp), fireAtInitialization};
            }
            return {wrapExprWithNullCheck(flp, new AstNeq{flp, currp(), prevp()}, senp),
                    fireAtInitialization};
        }
        case VEdgeType::ET_BOTHEDGE:  //
            if (fourstateExpr) {
                return {wrapExprWithNullCheck(
                            flp,
                            lsb(new AstOr{flp, new AstXor{flp, currXZp(), prevXZp()},
                                          new AstAnd{flp, new AstNot{flp, prevXZp()},
                                                     new AstXor{flp, currValp(), prevValp()}}}),
                            senp),
                        false};
            }
            return {
                wrapExprWithNullCheck(flp, lsb(new AstXor{flp, currp(), prevp()}), senp),
                false};
        case VEdgeType::ET_POSEDGE:  //
            if (fourstateExpr) {
                return {wrapExprWithNullCheck(
                            flp,
                            lsb(new AstAnd{
                                flp,
                                new AstAnd{flp, new AstOr{flp, currValp(), currXZp()},
                                           new AstOr{flp, prevXZp(), new AstNot{flp, prevValp()}}},
                                new AstNot{flp, new AstAnd{flp, prevXZp(), currXZp()}}}),
                            senp),
                        false};
            }
            return {wrapExprWithNullCheck(flp,
                                          lsb(new AstAnd{flp, currp(), new AstNot{flp, prevp()}}),
                                          senp),
                    false};
        case VEdgeType::ET_NEGEDGE:  //
            if (fourstateExpr) {
                return {wrapExprWithNullCheck(
                            flp,
                            lsb(new AstAnd{
                                flp,
                                new AstAnd{flp, new AstOr{flp, prevValp(), prevXZp()},
                                           new AstOr{flp, currXZp(), new AstNot{flp, currValp()}}},
                                new AstNot{flp, new AstAnd{flp, prevXZp(), currXZp()}}}),
                            senp),
                        false};
            }
            return {wrapExprWithNullCheck(flp,
                                          lsb(new AstAnd{flp, new AstNot{flp, currp()}, prevp()}),
                                          senp),
                    false};
        case VEdgeType::ET_EVENT: {
            UASSERT_OBJ(v3Global.hasEvents(), senItemp, "Inconsistent");

            // Static event controls bind to the event object that the expression denotes during
            // elaboration.  A later event-variable assignment changes the variable's handle, but
            // does not retarget an already elaborated always block.
            AstVarScope* const capturep
                = v3Global.assignsEvents() && senItemp->staticEvent() ? getEventCapture(senp)
                                                                     : nullptr;
            AstNodeExpr* const eventp
                = capturep ? static_cast<AstNodeExpr*>(
                                 new AstVarRef{flp, capturep, VAccess::READ})
                           : currp();

            // Clear 'fired' state when done (guarded if class member access)
            // Use the original event expression rather than the read-only expression returned by
            // getCurr().  In particular, associative-array selections must emit atWrite() here so
            // clearFired() receives a mutable VlAssignableEvent.
            AstNodeExpr* const clearTargetp = eventp->cloneTree(false);
            markWritable(clearTargetp);
            AstCMethodHard* const clearp
                = new AstCMethodHard{flp, clearTargetp, VCMethod::EVENT_CLEAR_FIRED};
            clearp->dtypeSetVoid();
            AstNodeStmt* const clearStmtp
                = wrapStmtWithNullCheck(flp, clearp->makeStmt(), senp);
            m_results.m_postUpdates.push_back(clearStmtp);
            m_results.m_postUpdateSources.push_back(senp);
            m_results.m_postUpdateKeys.push_back(nullptr);
            m_results.m_destructivePostUpdates.push_back(clearStmtp);
            if (capturep) m_results.m_staticEventClearUpdates.emplace(clearStmtp);

            // Get 'fired' state
            AstCMethodHard* const callp
                = new AstCMethodHard{flp, eventp, VCMethod::EVENT_IS_FIRED};
            callp->dtypeSetBit();
            AstNodeExpr* const firedp = wrapExprWithNullCheck(flp, callp, senp);
            if (const AstVarRef* const refp = VN_CAST(senp, VarRef)) {
                // The private NBA event must run so pending assignments finish settling.
                if (refp->varScopep() == v3Global.rootp()->nbaEventp()) return {firedp, false};
            }
            // Do not trigger user named-event processes after $finish.
            AstNodeExpr* const notFinishp
                = new AstCExpr{flp,
                               "VL_LIKELY(!vlSymsp->_vm_contextp__->gotFinish() && "
                               "!vlSymsp->_vm_contextp__->finishPending())",
                               1};
            return {new AstLogAnd{flp, notFinishp, firedp}, false};
        }
        case VEdgeType::ET_TRUE:  //
            if (fourstateExpr) {
                return {lsb(new AstAnd{flp, currValp(), new AstNot{flp, currXZp()}}), false};
            }
            return {currp(), false};
        case VEdgeType::ET_INITIAL_NBA:  //
            return {new AstConst{flp, AstConst::BitFalse{}}, true};
        default:  // LCOV_EXCL_START
            senItemp->v3fatalSrc("Unknown edge type");
            return {nullptr, false};
        }  // LCOV_EXCL_STOP
    }

public:
    // Returns the expression computing the trigger, and a bool indicating that
    // this trigger should be fired on the first evaluation (at initialization)
    std::pair<AstNodeExpr*, bool> build(const AstSenItem* senItemp) {
        auto term = createTerm(senItemp);
        if (AstNodeExpr* const condp = senItemp->condp()) {
            term.first = new AstAnd{senItemp->fileline(), condp->cloneTreePure(false), term.first};
        }
        return term;
    }

    // Returns the expression that fires this sensitivity at initialization, or null if it does
    // not fire. With X-edge emulation, X->1 is a posedge and X->0 is a negedge. Named events and
    // internal true expressions are never manufactured by X-edge emulation.
    AstNodeExpr* buildInitial(const AstSenItem* senItemp, bool emulateXEdge) {
        if (!emulateXEdge) return nullptr;
        FileLine* const flp = senItemp->fileline();
        AstNodeExpr* initialp = nullptr;
        if (senItemp->fourStateEdge() && senItemp->edgeType().anEdge()) {
            const auto stateBit = [&](int bit) {
                return new AstSel{flp, senItemp->sensp()->cloneTree(false), bit, 1};
            };
            switch (senItemp->edgeType()) {
            case VEdgeType::ET_POSEDGE: initialp = stateBit(1); break;
            case VEdgeType::ET_NEGEDGE: initialp = stateBit(0); break;
            case VEdgeType::ET_BOTHEDGE:
                initialp = new AstOr{flp, stateBit(1), stateBit(0)};
                break;
            default: VL_UNREACHABLE;
            }
        } else if (AstFourstateExpr* const fourp = VN_CAST(senItemp->sensp(), FourstateExpr)) {
            // Four-state lowering has already run. Build from the value/XZ rails rather
            // than leaving a FourstateExpr wrapper for the C++ emitter. An emulated
            // X edge reaches a known value only; X->X and X->Z are not edges.
            const auto valueBit = [flp](AstNodeExpr* const railp) {
                return new AstSel{flp, railp->cloneTree(false), 0, 1};
            };
            switch (senItemp->edgeType()) {
            case VEdgeType::ET_CHANGED:
            case VEdgeType::ET_HYBRID:
                initialp = new AstConst{flp, AstConst::BitTrue{}};
                break;
            case VEdgeType::ET_POSEDGE:
                initialp = new AstAnd{flp, valueBit(fourp->valuep()),
                                      new AstNot{flp, valueBit(fourp->xzp())}};
                break;
            case VEdgeType::ET_NEGEDGE:
                initialp = new AstAnd{flp, new AstNot{flp, valueBit(fourp->valuep())},
                                      new AstNot{flp, valueBit(fourp->xzp())}};
                break;
            case VEdgeType::ET_BOTHEDGE:
                initialp = new AstNot{flp, valueBit(fourp->xzp())};
                break;
            default: break;
            }
        } else {
            switch (senItemp->edgeType()) {
            case VEdgeType::ET_CHANGED:
            case VEdgeType::ET_HYBRID: initialp = new AstConst{flp, AstConst::BitTrue{}}; break;
            case VEdgeType::ET_BOTHEDGE: initialp = new AstConst{flp, AstConst::BitTrue{}}; break;
            case VEdgeType::ET_POSEDGE:
                initialp = new AstSel{flp, senItemp->sensp()->cloneTree(false), 0, 1};
                break;
            case VEdgeType::ET_NEGEDGE:
                initialp
                    = new AstNot{flp, new AstSel{flp, senItemp->sensp()->cloneTree(false), 0, 1}};
                break;
            case VEdgeType::ET_EVENT:
            case VEdgeType::ET_INITIAL_NBA:
            case VEdgeType::ET_TRUE: break;
            default: break;
            }
        }
        if (!initialp) return nullptr;
        if (AstNodeExpr* const condp = senItemp->condp()) {
            initialp = new AstAnd{flp, condp->cloneTreePure(false), initialp};
        }
        return wrapExprWithNullCheck(flp, initialp, senItemp->sensp());
    }

    // Like above, but for a whole SenTree
    std::pair<AstNodeExpr*, bool> build(const AstSenTree* senTreep) {
        FileLine* const flp = senTreep->fileline();
        AstNodeExpr* resultp = nullptr;
        bool firedAtInitialization = false;
        for (AstSenItem* senItemp = senTreep->sensesp(); senItemp;
             senItemp = VN_AS(senItemp->nextp(), SenItem)) {
            const auto& pair = build(senItemp);
            if (AstNodeExpr* termp = pair.first) {
                resultp = resultp ? new AstOr{flp, resultp, termp} : termp;
                firedAtInitialization |= pair.second;
            }
        }
        return {resultp, firedAtInitialization};
    }

    Results getResultsAndClearUpdates() {
        m_hasPreUpdate.clear();
        m_hasPostUpdate.clear();
        Results ans = std::move(m_results);
        m_results = {};
        return ans;
    }

    AstVarScope* staticEventCapture(const AstSenItem* const senItemp) const {
        if (!v3Global.assignsEvents() || senItemp->edgeType() != VEdgeType::ET_EVENT
            || !senItemp->staticEvent()) {
            return nullptr;
        }
        AstNode* scopeExprp = senItemp->sensp();
        if (AstVarRef* const refp = VN_CAST(scopeExprp, VarRef)) scopeExprp = refp->varScopep();
        const auto it = m_eventCaptures.find(*scopeExprp);
        UASSERT_OBJ(it != m_eventCaptures.end(), senItemp, "Missing static event capture");
        return it->second;
    }

    Results getAndClearResults() {
        m_curr.clear();
        m_prev.clear();
        m_hasPreUpdate.clear();
        m_hasPostUpdate.clear();
        return std::move(m_results);
    }

    // CONSTRUCTOR
    explicit SenExprBuilder(AstScope* scopep)
        : m_scopep{scopep} {}
};

#endif  // Guard
