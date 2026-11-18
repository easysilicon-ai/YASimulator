// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Generate randomization procedures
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
// V3Randomize's Transformations:
//
// Each randomize() method call:
//      Mark class of object on which randomize() is called
// Mark all classes that inherit from previously marked classed
// Mark all classes whose instances are randomized member variables of marked classes
// Each marked class:
//      * define a virtual randomize() method that randomizes its random variables
// Each call to randomize():
//      * define __Vrandwith### functions for randomize() calls with inline constraints and
//        put them into randomized classes
//      * in reusable library mode, put consumer-owned helpers on their caller with an
//        explicit receiver, keeping the randomized class declaration independent
//      * replace calls to randomize() that use inline constraints with calls to __Vrandwith###
//        functions
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "verilatedos.h"

#include "V3Randomize.h"

#include "V3Ast.h"
#include "V3Begin.h"
#include "V3EmitCBase.h"
#include "V3Error.h"
#include "V3FileLine.h"
#include "V3Global.h"
#include "V3MemberMap.h"
#include "V3Task.h"
#include "V3UniqueNames.h"

#include <queue>
#include <tuple>
#include <utility>

VL_DEFINE_DEBUG_FUNCTIONS;

// ######################################################################
// Determines if a class is used with randomization

enum ClassRandom : uint8_t {
    NONE,  // randomize() is not called
    IS_RANDOMIZED,  // randomize() is called
    IS_RANDOMIZED_GLOBAL,  // randomize() is called with global constraints
    IS_RANDOMIZED_INLINE,  // randomize() with args is called
    IS_STD_RANDOMIZED,  // std::randomize() is called
};

// ######################################################################
// Constants for global constraint processing

static constexpr const char* GLOBAL_CONSTRAINT_SEPARATOR = "__DT__";
static constexpr const char* BASIC_RANDOMIZE_FUNC_NAME = "__VBasicRand";

// Walk extends chain to find __Vrandmode variable (stored in AstClass::user2p).
// user2p is only set on the root class where __Vrandmode was created, so
// derived classes need this chain walk. Accepts AstNodeModule* for flexibility.
static AstVar* getRandModeVarFromClass(AstNodeModule* classp) {
    while (classp) {
        if (classp->user2p()) return VN_AS(classp->user2p(), Var);
        AstClass* const cp = VN_CAST(classp, Class);
        if (!cp || !cp->extendsp()) return nullptr;
        classp = cp->extendsp()->classp();
    }
    return nullptr;
}

// ######################################################################
// Establishes the target of a rand_mode() call

struct RandModeTarget final {
    // MEMBERS
    AstVar* const receiverp;  // Variable that is the target of the rand_mode() call
    AstNodeExpr* const fromp;  // Expression from which the rand_mode() call originates
    AstClass* const classp;  // Class in which rand_mode should be set

    // METHODS
    static RandModeTarget get(AstNodeExpr* fromp, AstNodeModule* modp) {
        if (!fromp) return {nullptr, nullptr, VN_AS(modp, Class)};
        if (AstCMethodHard* const methodHardp = VN_CAST(fromp, CMethodHard)) {
            return RandModeTarget::get(methodHardp->fromp(), modp);
        }
        if (AstArraySel* const arraySelp = VN_CAST(fromp, ArraySel)) {
            return RandModeTarget::get(arraySelp->fromp(), modp);
        }
        AstVar* receiverp = nullptr;
        AstClass* classp = VN_CAST(modp, Class);
        if (AstVarRef* const varrefp = VN_CAST(fromp, VarRef)) {
            receiverp = varrefp->varp();
            if (receiverp->isRand()) {
                fromp = nullptr;
                if (receiverp->lifetime().isStatic()) {
                    classp = VN_AS(varrefp->classOrPackagep(), Class);
                }
            }
        } else if (AstMemberSel* const memberSelp = VN_CAST(fromp, MemberSel)) {
            receiverp = memberSelp->varp();
            if (receiverp->isRand()) {
                fromp = memberSelp->fromp();
                classp = VN_AS(fromp->dtypep()->skipRefp(), ClassRefDType)->classp();
            }
        }
        UASSERT_OBJ(receiverp, fromp, "Unknown rand_mode() receiver");
        if (!receiverp->isRand()) {
            AstClassRefDType* const classRefDtp
                = VN_CAST(receiverp->dtypep()->skipRefp(), ClassRefDType);
            if (classRefDtp) classp = classRefDtp->classp();
        }
        return {receiverp, fromp, classp};
    }
};

// ######################################################################
// Stores info about a variable's rand_mode state/a constraint's constraint_mode state

union RandomizeMode final {
    // MEMBERS
    struct {
        bool usesMode : 1;  // Variable/constraint uses rand_mode/constraint_mode
        uint32_t index : 31;  // Index of var/constraint in rand_mode/constraint_mode vector
    };
    int asInt;  // Representation as int to be stored in nodep->user*
};

// A fixed unpacked array needs one rand_mode slot per element so an element
// selector can be controlled independently. Dynamically sized containers keep
// their existing aggregate slot; their element modes require resizable state.
static uint32_t randModeSlots(const AstVar* const varp) {
    const AstUnpackArrayDType* const dtypep
        = VN_CAST(varp->dtypep()->skipRefp(), UnpackArrayDType);
    return dtypep ? static_cast<uint32_t>(dtypep->elementsConst()) : 1U;
}

static const AstArraySel* findRandModeArraySel(const AstNodeExpr* exprp,
                                               const AstVar* const varp) {
    while (exprp) {
        if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            const AstNodeExpr* const basep = selp->fromp();
            if (const AstVarRef* const refp = VN_CAST(basep, VarRef)) {
                if (refp->varp() == varp) return selp;
            } else if (const AstMemberSel* const memberp = VN_CAST(basep, MemberSel)) {
                if (memberp->varp() == varp) return selp;
            }
            exprp = selp->fromp();
        } else if (const AstStructSel* const selp = VN_CAST(exprp, StructSel)) {
            exprp = selp->fromp();
        } else if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
            exprp = selp->fromp();
        } else if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
            exprp = methodp->fromp();
        } else {
            break;
        }
    }
    return nullptr;
}

static AstNodeExpr* randModeIndexp(FileLine* const fl, const AstVar* const varp,
                                   const AstNodeExpr* const accessp, const uint32_t base) {
    const AstArraySel* const selp
        = randModeSlots(varp) > 1 ? findRandModeArraySel(accessp, varp) : nullptr;
    if (!selp) return new AstConst{fl, base};
    AstAdd* const addp
        = new AstAdd{fl, new AstConst{fl, base}, selp->bitp()->cloneTreePure(false)};
    addp->dtypeSetUInt32();
    return addp;
}

// Look through unpacked array dimensions to the element type
static AstNodeDType* arrayElementDTypep(AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    while (dtypep->isNonPackedArray()) dtypep = dtypep->subDTypep()->skipRefp();
    return dtypep;
}

// Aggregate random variables recursively randomize class-valued members. Walk
// types without entering the classes themselves; callers control object recursion.
template <typename T_Action>
static void foreachRandClassType(const AstNodeDType* dtypep, const T_Action& action) {
    dtypep = dtypep->skipRefp();
    if (const AstClassRefDType* const classp = VN_CAST(dtypep, ClassRefDType)) {
        action(classp->classp());
    } else if (dtypep->isNonPackedArray()) {
        foreachRandClassType(dtypep->subDTypep(), action);
    } else if (const AstStructDType* const structp = VN_CAST(dtypep, StructDType)) {
        if (structp->packed()) return;
        for (const AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            foreachRandClassType(memberp->subDTypep(), action);
        }
    }
}

static bool hasRandClassType(const AstNodeDType* const dtypep) {
    bool found = false;
    foreachRandClassType(dtypep, [&](const AstClass*) { found = true; });
    return found;
}

//######################################################################
// Visitor that marks classes needing a randomize() method

class RandomizeMarkVisitor final : public VNVisitor {
    // NODE STATE
    // Cleared on Netlist
    //  AstClass::user1()       -> bool.  Set true to indicate needs randomize processing
    //  AstNodeModule::user1()  -> bool.  Set true to indicate needs std::randomize processing
    //  AstNodeExpr::user1()    -> bool.  Set true to indicate constraint expression depending on a
    //                                    randomized variable
    //  AstVar::user1()         -> bool.  Set true to indicate needs rand_mode
    //  AstVar::user2p()        -> AstNodeModule*. Pointer to containing module
    //  AstNodeFTask::user2p()  -> AstNodeModule*. Pointer to containing module
    //  AstMemberSel::user2p()  -> AstNodeModule*. Pointer to containing module
    const VNUser1InUse m_inuser1;
    const VNUser2InUse m_inuser2;

    using DerivedList = std::vector<AstClass*>;
    using BaseToDerivedMap = std::unordered_map<const AstClass*, DerivedList>;

    BaseToDerivedMap m_baseToDerivedMap;  // Mapping from base classes to classes that extend them
    std::vector<const AstClass*> m_baseOrder;  // First-seen order for deterministic propagation
    AstClass* m_classp = nullptr;  // Current class
    AstNode* m_constraintExprGenp = nullptr;  // Current constraint or constraint if expression
    AstNodeModule* m_modp;  // Current module
    AstNodeStmt* m_stmtp = nullptr;  // Current statement
    AstNodeFTaskRef* m_stdRandCallp = nullptr;  // Current std::randomize() call
    bool m_inStdWith = false;  // True when inside a 'with {}' clause
    std::set<AstNodeVarRef*> m_staticRefs;  // References to static variables under `with` clauses
    AstWith* m_withp = nullptr;  // Current 'with' constraint node

    // METHODS
    // Mark all rand variables in IS_RANDOMIZED_GLOBAL classes as globalConstrained
    void markGlobalConstrainedVars(AstClass* classp) {
        for (const AstClass* cp = classp; cp;
             cp = cp->extendsp() ? cp->extendsp()->classp() : nullptr) {
            for (AstNode* memberp = cp->stmtsp(); memberp; memberp = memberp->nextp()) {
                AstVar* const varp = VN_CAST(memberp, Var);
                if (!varp) continue;
                if (varp->rand().isRandomizable()) varp->globalConstrained(true);
            }
        }
    }
    // Check if a variable is listed in std::randomize() arguments
    bool isVarInStdRandomizeArgs(const AstVar* varp) const {
        if (!m_inStdWith || !m_stdRandCallp) return false;

        for (AstArg* argp = m_stdRandCallp->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
            const AstNodeExpr* exprp = argp->exprp();
            // Traverse through expression to find the base variable
            while (exprp) {
                if (const AstNodeVarRef* const varrefp = VN_CAST(exprp, NodeVarRef)) {
                    if (varrefp->varp() == varp) return true;
                    break;
                }
                if (const AstMemberSel* const memberselp = VN_CAST(exprp, MemberSel)) {
                    if (memberselp->varp() == varp) return true;
                    exprp = memberselp->fromp();
                } else if (const AstArraySel* const arrselp = VN_CAST(exprp, ArraySel)) {
                    exprp = arrselp->fromp();
                } else if (const AstStructSel* const strselp = VN_CAST(exprp, StructSel)) {
                    exprp = strselp->fromp();
                } else if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
                    exprp = methodp->fromp();
                } else {
                    break;
                }
            }
        }
        return false;
    }
    AstClass* inlineRandomizeTargetClassp() const {
        if (!m_withp || m_inStdWith) return nullptr;
        for (AstNode* nodep = m_withp; nodep; nodep = nodep->backp()) {
            const AstMethodCall* const callp = VN_CAST(nodep, MethodCall);
            if (!callp || callp->name() != "randomize") continue;
            const AstClassRefDType* const dtypep
                = VN_CAST(callp->fromp()->dtypep()->skipRefp(), ClassRefDType);
            return dtypep ? dtypep->classp() : nullptr;
        }
        return nullptr;
    }
    void markMembers(const AstClass* nodep) {
        for (const AstClass* classp = nodep; classp;
             classp = classp->extendsp() ? classp->extendsp()->classp() : nullptr) {
            for (AstNode* memberp = classp->stmtsp(); memberp; memberp = memberp->nextp()) {
                AstVar* const varp = VN_CAST(memberp, Var);
                if (!varp) continue;
                // If member is randomizable and of class type, mark its class
                if (varp->rand().isRandomizable()) {
                    foreachRandClassType(varp->dtypep(), [&](AstClass* const rclassp) {
                        if (!rclassp->user1()) {
                            rclassp->user1(IS_RANDOMIZED_GLOBAL);
                            markGlobalConstrainedVars(rclassp);
                            markMembers(rclassp);
                            markDerived(rclassp);
                        }
                    });
                    // If the class is randomized inline, all members use rand mode
                    if (nodep->user1() == IS_RANDOMIZED_INLINE) {
                        RandomizeMode randMode = {};
                        randMode.usesMode = true;
                        varp->user1(randMode.asInt);
                    }
                }
            }
        }
    }
    void markDerived(const AstClass* nodep) {
        const auto it = m_baseToDerivedMap.find(nodep);
        if (it != m_baseToDerivedMap.end()) {
            for (AstClass* const classp : it->second) {
                if (classp->user1() < nodep->user1()) {
                    classp->user1(nodep->user1());
                    markMembers(classp);
                    markDerived(classp);
                }
            }
        }
    }
    void markAllDerived() {
        for (const AstClass* const basep : m_baseOrder) {
            if (basep->user1()) markDerived(basep);
        }
    }
    void setPackageRefs() {
        for (AstNodeVarRef* staticRefp : m_staticRefs) {
            UINFO(9, "Updated classOrPackage ref for " << staticRefp->name());
            staticRefp->classOrPackagep(VN_AS(staticRefp->varp()->user2p(), NodeModule));
        }
    }
    void markNestedGlobalConstrainedRecurse(AstNode* nodep) {
        if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
            AstVar* const varp = refp->varp();
            if (varp->globalConstrained()) return;
            varp->globalConstrained(true);
        } else if (const AstMemberSel* const memberSelp = VN_CAST(nodep, MemberSel)) {
            if (memberSelp->varp()) {
                AstVar* const varp = memberSelp->varp();
                if (varp->globalConstrained()) return;
                varp->globalConstrained(true);
            }
            markNestedGlobalConstrainedRecurse(memberSelp->fromp());
        }
    }

    // Build MemberSel chain from variable path
    AstNodeExpr* buildMemberSelChain(AstVarRef* rootVarRefp, const std::vector<AstVar*>& path) {
        AstNodeExpr* exprp = rootVarRefp->cloneTree(false);
        for (AstVar* memberVarp : path) {
            AstMemberSel* memberSelp
                = new AstMemberSel{rootVarRefp->fileline(), exprp, memberVarp};
            memberSelp->user2p(m_classp);
            exprp = memberSelp;
        }
        return exprp;
    }

    // Process a single constraint during nested constraint cloning
    void processNestedConstraint(AstConstraint* const constrp, AstVarRef* rootVarRefp,
                                 const std::vector<AstVar*>& newPath, AstClass* targetClassp) {
        std::string pathPrefix = rootVarRefp->name();
        for (AstVar* pathMemberVarp : newPath) {
            pathPrefix += GLOBAL_CONSTRAINT_SEPARATOR + pathMemberVarp->name();
        }

        const std::string newName = pathPrefix + GLOBAL_CONSTRAINT_SEPARATOR + constrp->name();

        // Check if this constraint already exists in the target class
        bool isDuplicate = false;
        targetClassp->foreachMember([&](AstClass* const, AstConstraint* const existingConstrp) {
            if (existingConstrp->name() == newName) {
                // Multiple paths lead to same constraint - unsupported pattern
                isDuplicate = true;
            }
        });
        if (isDuplicate) return;

        AstConstraint* const cloneConstrp = constrp->cloneTree(false);
        cloneConstrp->name(newName);
        cloneConstrp->foreach([&](AstVarRef* varRefp) {
            if (varRefp->varp()->isClassMember()) {
                AstNodeExpr* const chainp = buildMemberSelChain(rootVarRefp, newPath);
                AstMemberSel* const finalSelp
                    = new AstMemberSel{varRefp->fileline(), chainp, varRefp->varp()};
                finalSelp->user2p(m_classp);
                varRefp->replaceWith(finalSelp);
                VL_DO_DANGLING(varRefp->deleteTree(), varRefp);
            }
        });

        // Add constraint directly to the target class
        targetClassp->addStmtsp(cloneConstrp);
        // Immediately iterate to set user1 marks
        iterateConst(cloneConstrp);
    }

    // Clone constraints from nested rand class members
    void cloneNestedConstraintsRecurse(AstVarRef* rootVarRefp, AstClass* classp,
                                       const std::vector<AstVar*>& pathToClass,
                                       AstClass* targetClassp) {
        for (AstNode* memberNodep = classp->membersp(); memberNodep;
             memberNodep = memberNodep->nextp()) {
            AstVar* const memberVarp = VN_CAST(memberNodep, Var);
            if (!memberVarp) continue;
            if (!memberVarp->rand().isRandomizable()) continue;
            const AstClassRefDType* const memberClassRefp
                = VN_CAST(memberVarp->dtypep()->skipRefp(), ClassRefDType);
            if (!memberClassRefp || !memberClassRefp->classp()) continue;

            AstClass* nestedClassp = memberClassRefp->classp();

            std::vector<AstVar*> newPath = pathToClass;
            newPath.push_back(memberVarp);
            // Replace all variable references inside the cloned constraint with proper
            // member selections
            nestedClassp->foreachMember(
                [&](AstClass* const containingClassp, AstConstraint* const constrp) {
                    processNestedConstraint(constrp, rootVarRefp, newPath, targetClassp);
                });
            cloneNestedConstraintsRecurse(rootVarRefp, nestedClassp, newPath, targetClassp);
        }
    }

    // Get randomized variables from (std::)randomize() arguments
    // and mark AstNodeModule nodes in which they are defined
    void handleRandomizeArgument(AstNodeExpr* exprp, AstVar* const varp, const bool stdRandomize) {
        // IEEE 1800-2023 18.11: "Arguments are limited to the names of properties
        // of the calling object; expressions are not allowed."
        // However, for compatibility with other simulators, we support complex
        // expressions like obj.member[idx].field in inline randomize().
        while (exprp) {
            AstVar* randVarp = nullptr;
            if (AstMemberSel* const memberSelp = VN_CAST(exprp, MemberSel)) {
                randVarp = memberSelp->varp();
                exprp = memberSelp->fromp();
            } else if (AstArraySel* const arraySelp = VN_CAST(exprp, ArraySel)) {
                exprp = arraySelp->fromp();
                continue;  // Skip ArraySel, continue traversing
            } else if (AstStructSel* const structSelp = VN_CAST(exprp, StructSel)) {
                exprp = structSelp->fromp();
                continue;  // Skip StructSel, continue traversing
            } else if (AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
                exprp = methodp->fromp();
                continue;
            } else if (AstVarRef* const varrefp = VN_CAST(exprp, VarRef)) {
                randVarp = varrefp->varp();
                varrefp->user1(true);
                varrefp->access(VAccess::READWRITE);
                exprp = nullptr;
            } else {
                // All invalid and unsupported expressions should be caught in V3Width
                exprp->v3fatalSrc("Unexpected expression type in randomize() argument");
            }
            UASSERT_OBJ(randVarp, exprp, "No rand variable found");
            if (randVarp == varp) return;
            AstNode* backp = randVarp;
            while (backp && !VN_IS(backp, NodeModule)) backp = backp->backp();
            if (stdRandomize) {
                UASSERT_OBJ(backp, randVarp, "No class or module found for rand variable");
                backp->user1(IS_STD_RANDOMIZED);
            } else {
                // Inline randomized then
                UASSERT_OBJ(VN_IS(backp, Class), randVarp,
                            "No class found for inline randomized variable");
                RandomizeMode randMode = {};
                randMode.usesMode = true;
                randVarp->user1(randMode.asInt);
                backp->user1(IS_RANDOMIZED_INLINE);
            }
        }
    }

    // VISITORS
    void visit(AstClass* nodep) override {
        VL_RESTORER(m_classp);
        VL_RESTORER(m_modp);
        m_modp = m_classp = nodep;
        iterateChildrenConst(nodep);
        if (v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(nodep)) {
            // Future consumers can control any declared rand variable or constraint. Keep the
            // mode layout and guarded implementation independent of which consumers exist now.
            for (AstNode* memberp = nodep->stmtsp(); memberp; memberp = memberp->nextp()) {
                if (const AstVar* const varp = VN_CAST(memberp, Var)) {
                    if (!varp->rand().isRandomizable()) continue;
                } else if (!VN_IS(memberp, Constraint)) {
                    continue;
                }
                RandomizeMode mode = {.asInt = memberp->user1()};
                mode.usesMode = true;
                memberp->user1(mode.asInt);
            }
        }
        if (nodep->extendsp()) {
            // Record derived class for inheritance hierarchy tracking
            const AstClass* const basep = nodep->extendsp()->classp();
            const auto result = m_baseToDerivedMap.try_emplace(basep);
            if (result.second) m_baseOrder.push_back(basep);
            result.first->second.push_back(nodep);
        }
    }
    void visit(AstNodeStmt* nodep) override {
        VL_RESTORER(m_stmtp);
        m_stmtp = nodep;
        iterateChildren(nodep);
        if (!nodep->backp()) VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        if (nodep->classOrPackagep() && nodep->classOrPackagep()->name() == "std")
            m_stdRandCallp = nodep;
        iterateChildrenConst(nodep);
        if (nodep->name() == "rand_mode") {
            AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall);
            AstNodeExpr* const fromp = methodCallp ? methodCallp->fromp() : nullptr;
            bool valid = true;
            if (VN_IS(fromp, StructSel)) {
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: 'rand_mode()' on unpacked struct element");
                valid = false;
            } else if (VN_IS(fromp, Sel)) {
                nodep->v3error("Cannot call 'rand_mode()' on packed array element");
                valid = false;
            } else if (AstCMethodHard* const methodHardp = VN_CAST(fromp, CMethodHard)) {
                if (methodHardp->method() == VCMethod::ARRAY_AT
                    || methodHardp->method() == VCMethod::ARRAY_AT_WRITE) {
                    // Element queries return the aggregate mode.  Element setters remain
                    // unsupported because they require independently tracked per-element state.
                    if (nodep->argsp()) {
                        nodep->v3warn(E_UNSUPPORTED,
                                      "Unsupported: 'rand_mode()' on dynamic array element");
                        valid = false;
                    }
                } else {
                    methodHardp->v3fatalSrc("Unknown rand_mode() receiver");
                }
            }
            if (!nodep->argsp() && VN_IS(nodep->backp(), StmtExpr)
                && !nodep->backp()->fileline()->warnIsOff(V3ErrorCode::IGNOREDRETURN)) {
                nodep->v3warn(
                    IGNOREDRETURN,
                    "Ignoring return value of non-void function (IEEE 1800-2023 13.4.1)");
                valid = false;
            }
            if (valid) {
                const RandModeTarget randModeTarget = RandModeTarget::get(fromp, m_classp);
                if ((!randModeTarget.receiverp || !randModeTarget.receiverp->isRand())
                    && !nodep->argsp()) {
                    // Vendor utility macros query every array property uniformly, including
                    // arrays that are not rand/randc. Commercial simulators return zero for
                    // this array-element form. Fold it here so it has no runtime cost, while
                    // retaining the IEEE diagnostic for scalar non-random variables.
                    if (VN_IS(fromp, ArraySel) || VN_IS(fromp, CMethodHard)) {
                        valid = false;
                    } else {
                        nodep->v3error(
                            "Cannot call 'rand_mode()' as a function on non-random variable");
                        valid = false;
                    }
                } else if (!randModeTarget.classp) {
                    nodep->v3error("Cannot call 'rand_mode()' on non-random, non-class variable");
                    valid = false;
                } else if (nodep->argsp() && !VN_IS(nodep->backp(), StmtExpr)) {
                    nodep->v3error("'rand_mode()' with arguments cannot be called as a function");
                    valid = false;
                } else if (randModeTarget.receiverp && randModeTarget.receiverp->isRand()) {
                    // Called on a rand member variable
                    RandomizeMode randMode = {};
                    randMode.usesMode = true;
                    randModeTarget.receiverp->user1(randMode.asInt);
                } else {
                    // Called on 'this' or a non-rand class instance
                    randModeTarget.classp->foreachMember([&](AstClass*, AstVar* varp) {
                        if (!varp->isRand()) return;
                        RandomizeMode randMode = {};
                        randMode.usesMode = true;
                        varp->user1(randMode.asInt);
                    });
                }
            }
            if (!valid) {
                if (!nodep->argsp() && !VN_IS(nodep->backp(), StmtExpr)) {
                    nodep->replaceWith(new AstConst{nodep->fileline(), 0});
                    VL_DO_DANGLING(nodep->deleteTree(), nodep);
                } else {
                    m_stmtp->unlinkFrBack();
                }
            }
            return;
        }

        if (nodep->name() == "constraint_mode") {
            bool valid = true;
            if (nodep->argsp() && !VN_IS(nodep->backp(), StmtExpr)) {
                nodep->v3error(
                    "'constraint_mode()' with arguments cannot be called as a function");
                valid = false;
            } else if (!nodep->argsp() && VN_IS(nodep->backp(), StmtExpr)
                       && !nodep->backp()->fileline()->warnIsOff(V3ErrorCode::IGNOREDRETURN)) {
                nodep->v3warn(
                    IGNOREDRETURN,
                    "Ignoring return value of non-void function (IEEE 1800-2023 13.4.1)");
                valid = false;
            }
            AstConstraint* constrp = nullptr;
            AstClass* classp = m_classp;
            if (const AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall)) {
                if (const AstConstraintRef* const constrRefp
                    = VN_CAST(methodCallp->fromp(), ConstraintRef)) {
                    constrp = constrRefp->constrp();
                    if (constrRefp->fromp()) classp = VN_AS(constrRefp->classOrPackagep(), Class);
                } else if (AstClassRefDType* classRefDtp
                           = VN_CAST(methodCallp->fromp()->dtypep()->skipRefp(), ClassRefDType)) {
                    classp = classRefDtp->classp();
                } else {
                    nodep->v3error("Cannot call 'constraint_mode()' on a non-class variable");
                    valid = false;
                }
            }
            if (!nodep->argsp() && !constrp) {
                nodep->v3error("Cannot call 'constraint_mode()' as a function on a variable");
                valid = false;
            }
            if (valid) {
                RandomizeMode constraintMode = {};
                constraintMode.usesMode = true;
                if (constrp) {
                    constrp->user1(constraintMode.asInt);
                } else {
                    classp->foreachMember([=](AstClass*, AstConstraint* constrp) {
                        constrp->user1(constraintMode.asInt);
                    });
                }
            } else {
                if (!nodep->argsp() && !VN_IS(nodep->backp(), StmtExpr)) {
                    nodep->replaceWith(new AstConst{nodep->fileline(), 0});
                    VL_DO_DANGLING(nodep->deleteTree(), nodep);
                } else {
                    m_stmtp->unlinkFrBack();
                }
            }
            return;
        }

        if (nodep->name() != "randomize") {
            // Propagate user1 from children (same pattern as visit(AstNodeExpr*))
            if (m_constraintExprGenp || m_inStdWith) {
                nodep->user1((nodep->op1p() && nodep->op1p()->user1())
                             || (nodep->op2p() && nodep->op2p()->user1())
                             || (nodep->op3p() && nodep->op3p()->user1())
                             || (nodep->op4p() && nodep->op4p()->user1()));
            }
            return;
        }
        AstClass* classp = m_classp;
        if (const AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall)) {
            if (const AstClassRefDType* const classRefp
                = VN_CAST(methodCallp->fromp()->dtypep()->skipRefp(), ClassRefDType)) {
                classp = classRefp->classp();
            }
        }
        if (classp) {
            if (!classp->user1()) classp->user1(IS_RANDOMIZED);
            markMembers(classp);
            // Clone constraints from all IS_RANDOMIZED_GLOBAL members
            classp->foreachMember([&](AstClass* const, AstVar* const memberVarp) {
                if (!memberVarp->rand().isRandomizable()) return;
                const AstNodeDType* const dtypep = memberVarp->dtypep()->skipRefp();
                const AstClassRefDType* const classRefp = VN_CAST(dtypep, ClassRefDType);
                if (!classRefp || !classRefp->classp()) return;
                AstClass* const memberClassp = classRefp->classp();
                if (memberClassp->user1() != IS_RANDOMIZED_GLOBAL) return;
                memberVarp->globalConstrained(true);
                // Clone constraints from this IS_RANDOMIZED_GLOBAL member class
                AstVarRef* rootVarRefp
                    = new AstVarRef{nodep->fileline(), classp, memberVarp, VAccess::READ};
                std::vector<AstVar*> emptyPath;
                memberClassp->foreachMember([&](AstClass* const, AstConstraint* const constrp) {
                    processNestedConstraint(constrp, rootVarRefp, emptyPath, classp);
                });
                cloneNestedConstraintsRecurse(rootVarRefp, memberClassp, emptyPath, classp);
                // Delete the temporary VarRef created for constraint cloning
                VL_DO_DANGLING(rootVarRefp->deleteTree(), rootVarRefp);
            });
        }
        if (nodep->classOrPackagep()->name() == "std") {
            m_stdRandCallp = nullptr;
            for (AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
                handleRandomizeArgument(argp->exprp(), nullptr, true);
            }
            return;
        }
        for (AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
            // randomize(null): handle before IS_RANDOMIZED_INLINE so the
            // check-only path does not allocate unused __Vrandmode slots.
            if (const AstConst* const constp = VN_CAST(argp->exprp(), Const)) {
                UASSERT_OBJ(constp->num().isNull(), constp,
                            "Non-null AstConst arg to randomize() should have been "
                            "rejected by V3Width");
                // SMT pin only handles scalars; nested-class constraints don't cascade.
                const bool hasUnsupportedMember
                    = classp->existsMember([](const AstClass*, const AstVar* memberVarp) {
                          if (!memberVarp->rand().isRandomizable()) return false;
                          const AstNodeDType* const dtp = memberVarp->dtypep()->skipRefp();
                          return VN_IS(dtp, UnpackArrayDType) || VN_IS(dtp, DynArrayDType)
                                 || VN_IS(dtp, QueueDType) || VN_IS(dtp, AssocArrayDType)
                                 || VN_IS(dtp, WildcardArrayDType) || VN_IS(dtp, ClassRefDType);
                      });
                if (hasUnsupportedMember) {
                    nodep->v3warn(E_UNSUPPORTED,
                                  "Unsupported: 'randomize(null)' on class with rand "
                                  "container or class member");
                }
                continue;
            }
            classp->user1(IS_RANDOMIZED_INLINE);
            AstVar* fromVarp = nullptr;  // If nodep is a method call, this is its receiver
            if (AstMethodCall* methodCallp = VN_CAST(nodep, MethodCall)) {
                if (AstMemberSel* const memberSelp = VN_CAST(methodCallp->fromp(), MemberSel)) {
                    fromVarp = memberSelp->varp();
                } else {
                    AstVarRef* const varrefp = VN_AS(methodCallp->fromp(), VarRef);
                    fromVarp = varrefp->varp();
                }
            }
            handleRandomizeArgument(argp->exprp(), fromVarp, false);
        }
        // A with-clause also needs rand-mode tracking when randomize() has no
        // argument list.  This includes rand members inherited from a base class.
        if (classp && nodep->withp()) classp->user1(IS_RANDOMIZED_INLINE);
        // Re-mark members after the class became inline-randomized above.
        if (classp && classp->user1() == IS_RANDOMIZED_INLINE) markMembers(classp);
    }
    void visit(AstConstraintUnique* nodep) override {
        VL_RESTORER(m_stmtp);
        VL_RESTORER(m_constraintExprGenp);
        m_stmtp = nodep;
        m_constraintExprGenp = nodep;
        iterateChildren(nodep);
        if (!nodep->backp()) VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstConstraintExpr* nodep) override {
        VL_RESTORER(m_constraintExprGenp);
        m_constraintExprGenp = nodep;
        iterateChildrenConst(nodep);
    }
    void visit(AstConstraintIf* nodep) override {
        {
            VL_RESTORER(m_constraintExprGenp);
            m_constraintExprGenp = nodep;
            iterateConst(nodep->condp());
        }
        iterateAndNextConstNull(nodep->thensp());
        iterateAndNextConstNull(nodep->elsesp());
    }
    void visit(AstNodeVarRef* nodep) override {
        if (!m_constraintExprGenp) return;

        if (nodep->varp()->lifetime().isStatic()) m_staticRefs.emplace(nodep);

        // Mark as randomizable if: rand-declared, or listed in std::randomize() args
        bool randInTarget = nodep->varp()->rand().isRandomizable();
        if (randInTarget) {
            if (AstClass* const targetClassp = inlineRandomizeTargetClassp()) {
                // A rand member of the caller is state when randomizing a different object.
                // Only members declared by the target class or one of its bases are solver vars.
                if (const AstClass* const ownerClassp = VN_CAST(nodep->varp()->user2p(), Class)) {
                    randInTarget = AstClass::isClassExtendedFrom(targetClassp, ownerClassp);
                }
            }
        }
        if (randInTarget && !(m_inStdWith && m_stdRandCallp)) {
            nodep->user1(true);
        } else if (isVarInStdRandomizeArgs(nodep->varp())) {
            nodep->user1(true);
        }
    }
    void visit(AstMemberSel* nodep) override {
        if (!m_constraintExprGenp) return;
        iterateChildrenConst(nodep);
        const bool randObject = nodep->fromp()->user1() || VN_IS(nodep->fromp(), LambdaArgRef);
        const bool randMember = nodep->varp()->rand().isRandomizable();
        const bool inStdWith = m_inStdWith && m_stdRandCallp;
        if (randObject && randMember && !inStdWith) {
            nodep->user1(true);
        } else if (inStdWith && isVarInStdRandomizeArgs(nodep->varp())) {
            nodep->user1(true);
            // Mark parent object for constraint expression visitor
            if (VN_IS(nodep->fromp(), VarRef)) nodep->fromp()->user1(true);
        }

        if (m_withp) {
            AstNode* backp = m_withp;
            while (backp->backp()) {
                if (const AstMethodCall* const callp = VN_CAST(backp, MethodCall)) {
                    AstClassRefDType* classdtype
                        = VN_AS(callp->fromp()->dtypep()->skipRefp(), ClassRefDType);
                    nodep->user2p(classdtype->classp());
                    break;
                }
                backp = backp->backp();
            }
        } else {
            nodep->user2p(m_modp);
        }
    }
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        m_modp = nodep;
        iterateChildrenConst(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        nodep->user2p(m_modp);
        iterateChildrenConst(nodep);
    }
    void visit(AstVar* nodep) override {
        nodep->user2p(m_modp);
        iterateChildrenConst(nodep);
    }
    void visit(AstWith* nodep) override {
        VL_RESTORER(m_withp);
        m_withp = nodep;
        if (m_stdRandCallp && nodep == m_stdRandCallp->withp()) m_inStdWith = true;
        iterateChildrenConst(nodep);
        m_inStdWith = false;
    }

    void visit(AstNodeExpr* nodep) override {
        iterateChildrenConst(nodep);
        if (!m_constraintExprGenp && !m_inStdWith) return;
        nodep->user1((nodep->op1p() && nodep->op1p()->user1())
                     || (nodep->op2p() && nodep->op2p()->user1())
                     || (nodep->op3p() && nodep->op3p()->user1())
                     || (nodep->op4p() && nodep->op4p()->user1()));
    }
    void visit(AstArg* nodep) override {
        iterateChildrenConst(nodep);
        if (!m_constraintExprGenp && !m_inStdWith) return;
        nodep->user1(nodep->exprp() && nodep->exprp()->user1());
    }

    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

public:
    // CONSTRUCTORS
    explicit RandomizeMarkVisitor(AstNode* nodep) {
        iterateConst(nodep);
        markAllDerived();
        setPackageRefs();
    }
    ~RandomizeMarkVisitor() override = default;
};

//######################################################################
// Visitor that turns constraints into template strings for solvers

class ConstraintExprVisitor final : public VNVisitor {
    // NODE STATE
    // AstVar::user3() -> bool. Handled in constraints
    // AstNodeExpr::user1()    -> bool. Depending on a randomized variable
    // AstMemberSel::user2p()  -> AstNodeModule*. Pointer to containing module
    // VNuser3InUse m_inuser3; (Allocated for use in RandomizeVisitor)

    AstClass* const m_classp;
    AstNodeFTask* const m_inlineInitTaskp;  // Method to add write_var calls to
                                            // (may be null, then new() is used)
    AstNodeFTask* const m_memberselInitTaskp;  // Fallback for membersel write_var when
                                               // classp has no randomize() (inherited members)
    AstVar* const m_genp;  // VlRandomizer variable of the class
    AstVar* m_randModeVarp;  // Relevant randmode state variable
    bool m_wantSingle = false;  // Whether to merge constraint expressions with LOGAND
    VMemberMap& m_memberMap;  // Member names cached for fast lookup
    bool m_structSel = false;  // Marks when inside structSel
    bool m_classArraySel = false;  // Array index is part of a class-member solver name
                                   // (used to format "%s.%s" for struct arrays and nested structs)
    std::set<std::string>& m_writtenVars;  // Track which variable paths have write_var generated
                                           // (shared across all constraints)
    std::set<std::string> m_inlineWrittenVars;  // Per-instance tracking for inline constraints
    std::set<std::string> m_uniformNestedRefs;  // Refs consumed while folding nested constraints
    std::set<AstVar*>* m_sizeConstrainedArraysp = nullptr;  // Arrays with size+element constraints
    AstNodeExpr* m_conditionp = nullptr;  // Condition under which current expression is defined
                                          // (nullptr == always defined)

    // Routes nested sub-objects with static rand vars when the outer class has none.
    AstVar* findStaticRandModeVarMember(AstClass* classp) const {
        while (true) {
            if (AstVar* const varp
                = VN_CAST(m_memberMap.findMember(classp, "__Vstaticrandmode"), Var)) {
                return varp;
            }
            AstClassExtends* const extendsp = classp->extendsp();
            if (!extendsp) return nullptr;
            classp = extendsp->classp();
        }
    }

    // Mark the one directly-referenced member; it must reach the solver even when it
    // carries no rand qualifier (the constraint refers to it).
    void markConstrainedRandMember(AstStructDType* const structp, const std::string& name) {
        AstMemberDType* const memberp
            = VN_CAST(m_memberMap.findMember(structp, name), MemberDType);
        UASSERT_OBJ(memberp, structp, "Constraint references unknown struct member " << name);
        memberp->markConstrainedRand(true);
    }

    // True when the aggregate is reached through rand-qualified struct members only
    bool isRandQualifiedPath(const AstNodeExpr* nodep) {
        while (nodep) {
            if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                if (AstStructDType* const structp
                    = VN_CAST(selp->fromp()->dtypep()->skipRefp(), StructDType)) {
                    const AstMemberDType* const memberp
                        = VN_CAST(m_memberMap.findMember(structp, selp->name()), MemberDType);
                    if (memberp && !memberp->rand().isRandomizable()) return false;
                }
                nodep = selp->fromp();
            } else if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                nodep = selp->fromp();
            } else if (const AstCMethodHard* const methodp = VN_CAST(nodep, CMethodHard)) {
                nodep = methodp->fromp();
            } else {
                break;
            }
        }
        return true;
    }

    // IEEE 1800-2023 18.4: all rand members of a rand unpacked struct are solved
    // concurrently, so unreferenced rand members must still reach the solver.
    static void markStructConstrainedRandRecurse(AstNodeDType* const dtypep) {
        AstStructDType* const structp = VN_CAST(arrayElementDTypep(dtypep), StructDType);
        if (!structp || structp->packed()) return;
        structp->markConstrainedRand(true);
        for (AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            // Non-rand members keep their value. TODO: randc members are solved as
            // plain rand (uniform); per-member cyclic state is not generated for structs.
            if (!memberp->rand().isRandomizable()) continue;
            memberp->markConstrainedRand(true);
            markStructConstrainedRandRecurse(memberp->subDTypep());
        }
    }

    // Build full path for a MemberSel chain (e.g., "obj.l2.l3.l4")
    std::string buildMemberPath(const AstMemberSel* const memberSelp) {
        const AstNode* fromp = memberSelp->fromp();
        if (const AstVarRef* const refp = VN_CAST(fromp, VarRef)) {
            // Base case: reached root VarRef
            return refp->name() + "." + memberSelp->name();
        } else if (const AstMemberSel* const selp = VN_CAST(fromp, MemberSel)) {
            // Recursive case: build path from outer levels
            return buildMemberPath(selp) + "." + memberSelp->name();
        }
        memberSelp->v3fatalSrc("Unexpected node type in MemberSel chain");
        return "";
    }

    static AstNodeExpr* getFromp(const AstNodeExpr* const nodep) {
        if (const AstCMethodHard* cmethp = VN_CAST(nodep, CMethodHard)) return cmethp->fromp();
        return getSelFromp(nodep);
    }

    static std::string extractSolveBeforeBaseName(const AstNodeExpr* exprp) {
        while (const AstNodeExpr* const fromp = getFromp(exprp)) exprp = fromp;
        if (const AstVarRef* const vrefp = VN_CAST(exprp, VarRef)) return vrefp->name();
        return "";
    }

    static void buildNamePrefix(AstCExpr* exprp, const AstNodeExpr* const nodep) {
        if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
            exprp->add("(\""s + refp->name());
            return;
        }

        const AstNodeExpr* const fromp = getFromp(nodep);
        if (fromp) buildNamePrefix(exprp, fromp);

        if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            exprp->add("." + selp->name());
        } else if (VN_IS(nodep, MemberSel)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: Nested array element access in global constraint");
            return;
        } else if (const AstCMethodHard* const cmethp = VN_CAST(nodep, CMethodHard)) {
            if (cmethp->method() == VCMethod::ARRAY_AT) {
                AstNodeExpr* const argp = cmethp->pinsp();
                exprp->add(".\" + vlToSolverHex(");
                exprp->add(argp->cloneTreePure(false));
                exprp->add(") + \"");
            } else {
                cmethp->v3fatalSrc("Unexpected CMethodHard: " << cmethp->prettyTypeName());
                return;
            }
        }
    }

    // Build a C++ expression (as AstNodeExpr) that evaluates to a const char*
    // containing the SMT variable name for a solve-before variable reference.
    // Handles simple vars, struct selects, and array element selects (for foreach).
    static AstCExpr* buildPathExpr(FileLine* const fl, const AstNodeExpr* nodep,
                                   const std::string selName) {
        AstCExpr* const exprp = new AstCExpr{fl, ""};
        buildNamePrefix(exprp, nodep);
        if (selName != "") {
            exprp->add(".");
            exprp->add(selName);
        }
        exprp->add("\")");
        return exprp;
    }
    // Build a C++ expression (as AstNodeExpr) that evaluates to a const char*
    // containing the SMT variable name for a solve-before variable reference.
    // Handles simple vars, member selects, and array element selects (for foreach).
    // Returns nullptr for unsupported expression types.
    // Helper: build a dynamic AstCExpr for "baseName[idx]" pattern
    AstCExpr* buildArraySelNameExpr(FileLine* fl, const std::string& baseName,
                                    const AstArraySel* selp) {
        AstCExpr* const p = new AstCExpr{fl, ""};
        p->add("(\""s + baseName + ".\" + vlToSolverHex(");
        p->add(selp->bitp()->cloneTreePure(false));
        p->add("))");
        p->dtypeSetString();
        return p;
    }

    // Helper: get fromp from MemberSel or StructSel
    static AstNodeExpr* getSelFromp(const AstNodeExpr* exprp) {
        if (const AstMemberSel* const mp = VN_CAST(exprp, MemberSel)) return mp->fromp();
        if (const AstStructSel* const sp = VN_CAST(exprp, StructSel)) return sp->fromp();
        return nullptr;
    }

    AstNodeExpr* buildSolveBeforeNameExpr(FileLine* fl, AstNodeExpr* exprp) {
        if (const AstVarRef* const varrefp = VN_CAST(exprp, VarRef)) {
            AstCExpr* const p = new AstCExpr{fl, AstCExpr::Pure{}, "\"" + varrefp->name() + "\"s"};
            p->dtypeSetString();
            return p;
        }
        // Handle MemberSel or StructSel (V3Width converts MemberSel -> StructSel for structs)
        if (AstNodeExpr* const selFromp = getSelFromp(exprp)) {
            const std::string selName = exprp->name();
            // Check if fromp chain contains ArraySel (e.g., cfg[i].w)
            if (const AstArraySel* const arrSelp = VN_CAST(selFromp, ArraySel)) {
                std::string baseName;
                if (const AstVarRef* const vp = VN_CAST(arrSelp->fromp(), VarRef)) {
                    baseName = vp->name();
                } else if (const AstMemberSel* const mp = VN_CAST(arrSelp->fromp(), MemberSel)) {
                    baseName = buildMemberPath(mp);
                }
                if (baseName.empty()) return nullptr;
                AstCExpr* const p = new AstCExpr{fl, ""};
                p->add("(\""s + baseName + ".\" + vlToSolverHex(");
                p->add(arrSelp->bitp()->cloneTreePure(false));
                p->add("))");
                p->dtypeSetString();
                return p;
            }
            // Static member path (obj.field)
            if (const AstVarRef* const vp = VN_CAST(selFromp, VarRef)) {
                const std::string path = vp->name() + "." + selName;
                AstCExpr* const p = new AstCExpr{fl, AstCExpr::Pure{}, "\"" + path + "\"s"};
                p->dtypeSetString();
                return p;
            }
            if (VN_IS(selFromp, MemberSel) || VN_IS(selFromp, StructSel)
                || VN_IS(selFromp, CMethodHard)) {
                AstCExpr* const p = buildPathExpr(fl, selFromp, selName);
                p->dtypeSetString();
                return p;
            }
            return nullptr;
        }
        if (VN_IS(exprp, CMethodHard)) {
            AstCExpr* const p = buildPathExpr(fl, exprp, "");
            p->dtypeSetString();
            return p;
        }
        if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            // arr[i] -> dynamic name
            std::string baseName;
            if (const AstVarRef* const vp = VN_CAST(selp->fromp(), VarRef)) {
                baseName = vp->name();
            } else if (const AstMemberSel* const mp = VN_CAST(selp->fromp(), MemberSel)) {
                baseName = buildMemberPath(mp);
            }
            if (baseName.empty()) return nullptr;
            return buildArraySelNameExpr(fl, baseName, selp);
        }
        // Packed struct member: SEL(ARRAYSEL(...)) -- bit select on array element.
        // Solver registers the whole element, so promote to array element level.
        if (const AstSel* const bitSelp = VN_CAST(exprp, Sel)) {
            return buildSolveBeforeNameExpr(fl, bitSelp->fromp());
        }
        return nullptr;
    }

    AstSFormatF* getConstFormat(AstNodeExpr* nodep) {
        return new AstSFormatF{nodep->fileline(), (nodep->width() & 3) ? "#b%b" : "#x%x", false,
                               nodep};
    }
    bool editFormat(AstNodeExpr* nodep) {
        if (nodep->user1()) return false;
        // Replace computable expression with SMT constant
        VNRelinker handle;
        nodep->unlinkFrBack(&handle);
        handle.relink(getConstFormat(nodep));
        return true;
    }
    AstNodeExpr* wrapWithCond(AstNodeExpr* const exprp, AstNodeExpr* const condp,
                              const int width) {
        if (condp) {
            FileLine* const flp = exprp->fileline();
            return new AstCond{
                flp, condp, exprp,
                getConstFormat(new AstConst{flp, AstConst::WidthedValue{}, width, 0})};
        }
        return exprp;
    }
    AstSFormatF* editSMT(AstNodeExpr* nodep, AstNodeExpr* lhsp = nullptr,
                         AstNodeExpr* rhsp = nullptr, AstNodeExpr* thsp = nullptr) {
        // Replace incomputable (result-dependent) expression with SMT expression
        std::string smtExpr = nodep->emitSMT();  // Might need child width (AstExtend)
        if (smtExpr == "") {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported expression inside constraint");
            return nullptr;
        }

        const int lhsWidth = lhsp ? lhsp->width() : 0;
        const int rhsWidth = rhsp ? rhsp->width() : 0;
        const int thsWidth = thsp ? thsp->width() : 0;
        AstNodeExpr* lhsCondp = nullptr;
        AstNodeExpr* rhsCondp = nullptr;
        AstNodeExpr* thsCondp = nullptr;

        if (lhsp) {
            VL_RESTORER(m_conditionp);
            m_conditionp = nullptr;
            lhsp = VN_AS(iterateSubtreeReturnEdits(lhsp->backp() ? lhsp->unlinkFrBack() : lhsp),
                         NodeExpr);
            lhsCondp = m_conditionp;
        }
        if (rhsp) {
            VL_RESTORER(m_conditionp);
            m_conditionp = nullptr;
            rhsp = VN_AS(iterateSubtreeReturnEdits(rhsp->backp() ? rhsp->unlinkFrBack() : rhsp),
                         NodeExpr);
            rhsCondp = m_conditionp;
        }
        if (thsp) {
            VL_RESTORER(m_conditionp);
            m_conditionp = nullptr;
            thsp = VN_AS(iterateSubtreeReturnEdits(thsp->backp() ? thsp->unlinkFrBack() : thsp),
                         NodeExpr);
            thsCondp = m_conditionp;
        }

        AstNodeExpr* argsp = nullptr;
        for (string::iterator pos = smtExpr.begin(); pos != smtExpr.end(); ++pos) {
            if (pos[0] == '%') {
                ++pos;
                switch (pos[0]) {
                case '%': break;
                case 'l':
                    pos[0] = 's';
                    UASSERT_OBJ(lhsp, nodep, "emitSMT() references undef node");
                    argsp = AstNode::addNext(argsp, wrapWithCond(lhsp, lhsCondp, lhsWidth));
                    lhsp = nullptr;
                    break;
                case 'r':
                    pos[0] = 's';
                    UASSERT_OBJ(rhsp, nodep, "emitSMT() references undef node");
                    argsp = AstNode::addNext(argsp, wrapWithCond(rhsp, rhsCondp, rhsWidth));
                    rhsp = nullptr;
                    break;
                case 't':
                    pos[0] = 's';
                    UASSERT_OBJ(thsp, nodep, "emitSMT() references undef node");
                    argsp = AstNode::addNext(argsp, wrapWithCond(thsp, thsCondp, thsWidth));
                    thsp = nullptr;
                    break;
                default: nodep->v3fatalSrc("Unknown emitSMT format code: %" << pos[0]); break;
                }
            }
        }
        UASSERT_OBJ(!lhsp, nodep, "Missing emitSMT %l for " << lhsp);
        UASSERT_OBJ(!rhsp, nodep, "Missing emitSMT %r for " << rhsp);
        UASSERT_OBJ(!thsp, nodep, "Missing emitSMT %t for " << thsp);
        AstSFormatF* const newp = new AstSFormatF{nodep->fileline(), smtExpr, false, argsp};
        if (m_structSel && newp->name() == "(select %s %s)") {
            newp->name("%s.%s");
            if (!VN_IS(nodep, AssocSel))
                newp->exprsp()->nextp()->name(m_classArraySel ? "%08x" : "%x");
        }
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        return newp;
    }

    // editSingle() variant for a single already-detached item
    AstNodeExpr* editDetachedSingle(FileLine* fl, AstNode* itemsp) {
        UASSERT_OBJ(!itemsp->nextp(), itemsp, "editDetachedSingle got a list");
        VL_RESTORER(m_wantSingle);
        m_wantSingle = true;

        AstBegin* const tempp = new AstBegin{fl, "[EditWrapper]", itemsp, false};
        VL_DO_DANGLING(iterateAndNextNull(tempp->stmtsp()), itemsp);
        AstNode* relp = tempp->stmtsp();
        if (relp) relp->unlinkFrBackWithNext();
        VL_DO_DANGLING(tempp->deleteTree(), tempp);
        if (!relp) return nullptr;

        AstNodeExpr* const exprsp = VN_CAST(relp, NodeExpr);
        UASSERT_OBJ(exprsp, relp, "Single not expression?");
        return exprsp;
    }

    AstNodeExpr* editSingle(FileLine* fl, AstNode* itemsp) {
        if (!itemsp) return nullptr;

        VL_RESTORER(m_wantSingle);
        m_wantSingle = true;

        {
            // itemsp may be an in-tree list or an already-detached one
            AstBegin* const tempp
                = new AstBegin{fl, "[EditWrapper]",
                               itemsp->backp() ? itemsp->unlinkFrBackWithNext() : itemsp, false};
            VL_DO_DANGLING(iterateAndNextNull(tempp->stmtsp()), itemsp);
            itemsp = tempp->stmtsp();
            if (itemsp) itemsp->unlinkFrBackWithNext();
            VL_DO_DANGLING(tempp->deleteTree(), tempp);
        }
        if (!itemsp) return nullptr;

        AstNodeExpr* exprsp = VN_CAST(itemsp, NodeExpr);
        UASSERT_OBJ(exprsp, itemsp, "Single not expression?");

        if (!exprsp->nextp()) return exprsp;

        std::ostringstream fmt;
        fmt << "(bvand";
        for (AstNode* itemp = exprsp; itemp; itemp = itemp->nextp()) fmt << " %s";
        fmt << ')';
        return new AstSFormatF{fl, fmt.str(), false, exprsp};
    }

    AstNodeExpr* newSel(FileLine* fl, AstNodeExpr* arrayp, AstNodeExpr* idxp) {
        // similar to V3WidthSel.cpp
        // skipRefp() unwraps typedef wrappers (AstRefDType) so the dtype kind
        // checks below recognize types spelled as `typedef <scalar> <name>[$]`.
        AstNodeDType* const arrDtp = arrayp->unlinkFrBack()->dtypep()->skipRefp();
        AstNodeExpr* selp = nullptr;
        if (VN_IS(arrDtp, QueueDType) || VN_IS(arrDtp, DynArrayDType))
            selp = new AstCMethodHard{fl, arrayp, VCMethod::ARRAY_AT, idxp};
        else if (VN_IS(arrDtp, UnpackArrayDType))
            selp = new AstArraySel{fl, arrayp, idxp};
        else if (VN_IS(arrDtp, AssocArrayDType))
            selp = new AstAssocSel{fl, arrayp, idxp};
        UASSERT_OBJ(selp, arrayp, "Selecting from non-array?");
        selp->dtypep(arrDtp->subDTypep());
        return selp;
    }

    // Convert expression to target width using extend or truncate as needed
    AstNodeExpr* adjustWidth(FileLine* fl, AstNodeExpr* exprp, int targetWidth,
                             VSigning targetSigning) {
        const int exprWidth = exprp->width();
        if (targetWidth > exprWidth) {
            // Extend to match target width
            AstNodeExpr* const result = new AstExtend{fl, exprp, targetWidth};
            result->dtypeSetLogicSized(targetWidth, targetSigning);
            return result;
        } else if (targetWidth < exprWidth) {
            // Truncate to match target width
            AstNodeExpr* const result = new AstSel{fl, exprp, 0, targetWidth};
            result->dtypeSetLogicSized(targetWidth, targetSigning);
            return result;
        } else {
            // Width already matches
            return exprp;
        }
    }

    // Extract return expression from a simple function body, or nullptr if too complex.
    // Uses foreach to walk all assigns regardless of body organization (JumpBlock nesting etc.).
    // Takes the last assignment to the return variable -- the first is the initializer.
    AstNodeExpr* extractReturnExpr(AstFunc* funcp) {
        AstVar* const retVarp = VN_CAST(funcp->fvarp(), Var);
        if (!retVarp) return nullptr;
        AstNodeExpr* retExprp = nullptr;
        int assignCount = 0;
        funcp->foreach([&](AstAssign* assignp) {
            AstVarRef* const lhsp = VN_CAST(assignp->lhsp(), VarRef);
            if (!lhsp || lhsp->varp() != retVarp) return;
            retExprp = assignp->rhsp();
            ++assignCount;
        });
        // Simple function: initializer + return (2) or just return (1)
        if (assignCount > 2 || !retExprp) return nullptr;
        return retExprp;
    }

    // Bottom-up user1 propagation on inlined expression tree
    void propagateUser1InlineRecurse(AstNodeExpr* nodep) {
        if (VN_IS(nodep, NodeVarRef)) {
            nodep->user1(VN_AS(nodep, NodeVarRef)->varp()->rand().isRandomizable());
            return;
        }
        if (VN_IS(nodep, Const)) {
            nodep->user1(false);
            return;
        }
        int anyChild = false;  // Used as bool
        if (AstNodeExpr* const cp = VN_CAST(nodep->op1p(), NodeExpr)) {
            propagateUser1InlineRecurse(cp);
            anyChild |= cp->user1();
        }
        if (AstNodeExpr* const cp = VN_CAST(nodep->op2p(), NodeExpr)) {
            propagateUser1InlineRecurse(cp);
            anyChild |= cp->user1();
        }
        if (AstNodeExpr* const cp = VN_CAST(nodep->op3p(), NodeExpr)) {
            propagateUser1InlineRecurse(cp);
            anyChild |= cp->user1();
        }
        if (AstNodeExpr* const cp = VN_CAST(nodep->op4p(), NodeExpr)) {
            propagateUser1InlineRecurse(cp);
            anyChild |= cp->user1();
        }
        nodep->user1(anyChild);
    }

    // Prepend procedural setup statements stored on user3p to the statements that will become
    // the body of the generated AstForeach.  These include per-element dist bucket draws and
    // solve-before calls hoisted out of conditional constraint expressions.
    static AstNode* prependDistPreamble(AstConstraintForeach* nodep, AstNode* bodyp) {
        AstNode* const preamblep = nodep->user3p();
        if (!preamblep) return bodyp;
        nodep->user3p(nullptr);
        if (bodyp) preamblep->addNext(bodyp);
        return preamblep;
    }

    static void appendForeachPreamble(AstConstraintForeach* foreachp, AstNode* stmtsp) {
        if (!stmtsp) return;
        if (AstNode* const preamblep = foreachp->user3p()) {
            preamblep->addNext(stmtsp);
        } else {
            foreachp->user3p(stmtsp);
        }
    }

    AstNode* makeSolveBeforeCalls(AstConstraintBefore* nodep) {
        FileLine* const fl = nodep->fileline();
        AstNodeModule* const genModp = VN_AS(m_genp->user2p(), NodeModule);
        AstNode* callsp = nullptr;

        for (AstNodeExpr* lhsp = nodep->lhssp(); lhsp; lhsp = VN_CAST(lhsp->nextp(), NodeExpr)) {
            if (VN_IS(lhsp->dtypep()->skipRefp(), AssocArrayDType)) {
                lhsp->v3warn(E_UNSUPPORTED,
                             "Unsupported: 'solve ... before' with associative array");
                return callsp;
            }
            AstNodeExpr* const lhsTestp = buildSolveBeforeNameExpr(fl, lhsp);
            if (!lhsTestp) {
                lhsp->v3fatalSrc("Unexpected expression type in solve...before lhs");
                continue;
            }
            VL_DO_DANGLING(lhsTestp->deleteTree(), lhsTestp);
            for (AstNodeExpr* rhsp = nodep->rhssp(); rhsp;
                 rhsp = VN_CAST(rhsp->nextp(), NodeExpr)) {
                if (VN_IS(rhsp->dtypep()->skipRefp(), AssocArrayDType)) {
                    rhsp->v3warn(E_UNSUPPORTED,
                                 "Unsupported: 'solve ... before' with associative array");
                    return callsp;
                }
                AstNodeExpr* const rhsNamep = buildSolveBeforeNameExpr(fl, rhsp);
                if (!rhsNamep) {
                    rhsp->v3fatalSrc("Unexpected expression type in solve...before rhs");
                    continue;
                }
                AstCMethodHard* const callp = new AstCMethodHard{
                    fl, new AstVarRef{fl, genModp, m_genp, VAccess::READWRITE},
                    VCMethod::RANDOMIZER_SOLVE_BEFORE};
                callp->dtypeSetVoid();
                callp->addPinsp(buildSolveBeforeNameExpr(fl, lhsp));
                callp->addPinsp(rhsNamep);
                callsp = AstNode::addNext(callsp, callp->makeStmt());
            }
        }
        return callsp;
    }

    void hoistForeachSolveBefore(AstNode* itemsp, AstConstraintForeach* foreachp,
                                 AstNodeExpr* guardp = nullptr, bool guardRandom = false) {
        for (AstNode *nextp, *itemp = itemsp; itemp; itemp = nextp) {
            nextp = itemp->nextp();
            if (AstConstraintBefore* const beforep = VN_CAST(itemp, ConstraintBefore)) {
                if (guardRandom) {
                    beforep->v3warn(
                        E_UNSUPPORTED,
                        "Unsupported: conditional 'solve ... before' depending on a randomized "
                        "expression");
                } else if (AstNode* callsp = makeSolveBeforeCalls(beforep)) {
                    if (guardp)
                        callsp = new AstIf{beforep->fileline(), guardp->cloneTree(false), callsp};
                    appendForeachPreamble(foreachp, callsp);
                }
                VL_DO_DANGLING(pushDeletep(beforep->unlinkFrBack()), beforep);
                continue;
            }
            AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf);
            if (!ifp) continue;
            AstNodeExpr* const condp = ifp->condp();
            AstNodeExpr* thenGuardp = condp->cloneTree(false);
            AstNodeExpr* elseGuardp = new AstLogNot{condp->fileline(), condp->cloneTree(false)};
            if (guardp) {
                thenGuardp
                    = new AstLogAnd{condp->fileline(), guardp->cloneTree(false), thenGuardp};
                elseGuardp
                    = new AstLogAnd{condp->fileline(), guardp->cloneTree(false), elseGuardp};
            }
            const bool branchRandom = guardRandom || condp->user1();
            hoistForeachSolveBefore(ifp->thensp(), foreachp, thenGuardp, branchRandom);
            hoistForeachSolveBefore(ifp->elsesp(), foreachp, elseGuardp, branchRandom);
            VL_DO_DANGLING(pushDeletep(thenGuardp), thenGuardp);
            VL_DO_DANGLING(pushDeletep(elseGuardp), elseGuardp);
        }
    }

    // Create SFormatF for array dereference inside solver
    AstSFormatF* createSolverArrDerefp(FileLine* const fl, AstNodeExpr* const arrExprp,
                                       AstNodeExpr* const idxExprp) {
        AstNodeExpr* const argsp = AstNode::addNext(arrExprp, idxExprp);
        AstSFormatF* const formatp = new AstSFormatF{fl, "(select %s %s)", false, argsp};
        return formatp;
    }

    // VISITORS
    void visit(AstNodeVarRef* nodep) override {
        AstVar* varp = nodep->varp();
        if (varp->user4p()) {
            bool isSizeRef = false;
            if (AstCMethodHard* const methodp = VN_CAST(nodep->backp(), CMethodHard)) {
                if (methodp->method() == VCMethod::ASSOC_SIZE
                    || methodp->method() == VCMethod::DYN_SIZE) {
                    isSizeRef = true;
                }
            }
            if (!isSizeRef && m_sizeConstrainedArraysp) { m_sizeConstrainedArraysp->insert(varp); }
        }

        // Check if this variable is marked as globally constrained
        const bool isGlobalConstrained = nodep->varp()->globalConstrained();

        AstMemberSel* memberselp = nullptr;
        bool structSelOrCMeth = false;
        std::string smtName;
        if (VN_IS(nodep->backp(), MemberSel)) {
            // Build complete path from topmost MemberSel
            AstNode* topMemberSel = nodep->backp();
            while (VN_IS(topMemberSel->backp(), MemberSel)) {
                topMemberSel = topMemberSel->backp();
            }
            memberselp = VN_AS(topMemberSel, MemberSel)->cloneTree(false);
            smtName = buildMemberPath(memberselp);
        } else if (VN_IS(nodep->backp(), StructSel) || VN_IS(nodep->backp(), CMethodHard)) {
            // Build complete path for topmost StructSel or CMethodHard::ARRAY_AT
            AstNode* topNodep = nodep->backp();
            while (VN_IS(topNodep->backp(), StructSel) || VN_IS(topNodep->backp(), CMethodHard)) {
                topNodep = topNodep->backp();
            }

            if (VN_IS(topNodep, StructSel) || VN_IS(topNodep, CMethodHard)) {
                structSelOrCMeth = true;
            }

            memberselp = VN_CAST(topNodep, MemberSel);
            if (memberselp) smtName = buildMemberPath(memberselp);

            // Above functions returned empty string, unrecognized node type,
            // Using nodep->name();
            if (smtName == "") smtName = nodep->name();
        } else {
            // No MemberSel, StructSel or CMethodHard:at : just variable name
            smtName = nodep->name();
        }

        if (memberselp) varp = memberselp->varp();
        AstNodeModule* const classOrPackagep = nodep->classOrPackagep();
        const RandomizeMode randMode = {.asInt = varp->user1()};
        if (!randMode.usesMode && editFormat(nodep)) return;

        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        AstNodeExpr* exprp;
        if (randMode.usesMode) {
            // Use AstSFormatF (not AstConst{String}) to prevent editFormat/V3Const
            // from reformatting the SMT variable name into a hex literal
            exprp = new AstSFormatF{nodep->fileline(), smtName, false, nullptr};

            // Get const format, using memberselp if available for correct width/value
            AstNodeExpr* constFormatp = memberselp ? getConstFormat(memberselp->cloneTree(false))
                                                   : getConstFormat(nodep);

            // Static rand vars route through the var's owning class's static array
            // (may differ from m_classp when the rand var lives in a sub-object).
            AstNodeExpr* randModeAccess;
            const bool varIsStatic = varp->lifetime().isStatic();
            AstClass* const varOwningClassp
                = varIsStatic ? VN_CAST(varp->user2p(), Class) : nullptr;
            AstVar* const ownerStaticRandModeVarp
                = varOwningClassp ? findStaticRandModeVarMember(varOwningClassp) : nullptr;
            if (varIsStatic && ownerStaticRandModeVarp) {
                randModeAccess = new AstVarRef{
                    varp->fileline(), VN_AS(ownerStaticRandModeVarp->user2p(), NodeModule),
                    ownerStaticRandModeVarp, VAccess::READ};
            } else if (memberselp) {
                AstNodeModule* const varClassp = VN_AS(varp->user2p(), NodeModule);
                AstVar* const effectiveRandModeVarp = getRandModeVarFromClass(varClassp);
                if (effectiveRandModeVarp) {
                    // Member's class has randmode, use it
                    AstNodeExpr* parentAccess = memberselp->fromp()->cloneTree(false);
                    AstMemberSel* randModeSel
                        = new AstMemberSel{varp->fileline(), parentAccess, effectiveRandModeVarp};
                    randModeSel->dtypep(effectiveRandModeVarp->dtypep());
                    randModeAccess = randModeSel;
                } else {
                    // Member's class has no randmode, use current scope's randmode
                    UASSERT_OBJ(m_randModeVarp, nodep, "No m_randModeVarp");
                    randModeAccess = new AstVarRef{varp->fileline(),
                                                   VN_AS(m_randModeVarp->user2p(), NodeModule),
                                                   m_randModeVarp, VAccess::READ};
                }
            } else {
                UASSERT_OBJ(m_randModeVarp, nodep, "No m_randModeVarp");
                randModeAccess
                    = new AstVarRef{varp->fileline(), VN_AS(m_randModeVarp->user2p(), NodeModule),
                                    m_randModeVarp, VAccess::READ};
            }

            AstCMethodHard* const atp
                = new AstCMethodHard{nodep->fileline(), randModeAccess, VCMethod::ARRAY_AT,
                                     new AstConst{nodep->fileline(), randMode.index}};
            atp->dtypeSetUInt32();
            exprp = new AstCond{varp->fileline(), atp, exprp, constFormatp};
            exprp->user1(true);  // Mark as formatted
        } else {
            exprp = new AstSFormatF{nodep->fileline(), smtName, false, nullptr};
            if (!isGlobalConstrained) VL_DO_DANGLING(pushDeletep(nodep), nodep);
        }
        // else: Global constraints keep nodep alive for write_var processing
        relinker.relink(exprp);

        // Global / inline / class-level member-select refs key on the full path
        // (so same-type sub-objects c1.x, c2.x stay distinct); a plain class-level
        // variable keys on user3(). Inline helpers each own a separate solver, including
        // when they constrain the same nested object path.
        const bool alreadyWritten = m_inlineInitTaskp ? m_inlineWrittenVars.count(smtName) > 0
                                    : isGlobalConstrained || memberselp
                                        ? m_writtenVars.count(smtName) > 0
                                        : varp->user3();
        const bool shouldWriteVar = !alreadyWritten;
        if (shouldWriteVar) {
            // Track this variable path as written
            if (!m_inlineInitTaskp && (isGlobalConstrained || memberselp))
                m_writtenVars.insert(smtName);
            if (m_inlineInitTaskp) m_inlineWrittenVars.insert(smtName);
            // For global constraints, delete nodep after processing
            if (isGlobalConstrained && !nodep->backp()) VL_DO_DANGLING(pushDeletep(nodep), nodep);

            bool isClassRefArray = false;
            bool isUnpackedClassRefArray = false;
            AstClassRefDType* elemClassRefDtp = nullptr;
            {
                AstNodeDType* varDtp = varp->dtypep()->skipRefp();
                if (varDtp->isNonPackedArray()) {
                    AstNodeDType* const elemDtp = varDtp->subDTypep()->skipRefp();
                    elemClassRefDtp = VN_CAST(elemDtp, ClassRefDType);
                    if (elemClassRefDtp) {
                        isClassRefArray = true;
                        isUnpackedClassRefArray = VN_IS(varDtp, UnpackArrayDType);
                    }
                }
            }

            if (isClassRefArray) {
                FileLine* const fl = varp->fileline();
                AstClass* const elemClassp = elemClassRefDtp->classp();
                AstNodeModule* const varClassp = VN_AS(varp->user2p(), NodeModule);
                const auto newArrayRefp = [&](VAccess access) -> AstNodeExpr* {
                    if (memberselp) {
                        AstMemberSel* const refp = memberselp->cloneTree(false);
                        refp->foreach([access](AstVarRef* varrefp) { varrefp->access(access); });
                        return refp;
                    }
                    AstVarRef* const refp = new AstVarRef{fl, varClassp, varp, access};
                    refp->classOrPackagep(classOrPackagep);
                    return refp;
                };

                AstVar* const iterVarp
                    = new AstVar{fl, VVarType::BLOCKTEMP, "__Vi", varp->findUInt32DType()};
                iterVarp->funcLocal(true);
                iterVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

                AstNode* const stmtsp = iterVarp;
                stmtsp->addNext(new AstAssign{fl, new AstVarRef{fl, iterVarp, VAccess::WRITE},
                                              new AstConst{fl, 0}});

                AstNodeExpr* sizep;
                if (isUnpackedClassRefArray) {
                    const int arraySize
                        = VN_AS(varp->dtypep()->skipRefp(), UnpackArrayDType)->elementsConst();
                    sizep = new AstConst{fl, static_cast<uint32_t>(arraySize)};
                } else {
                    AstCMethodHard* const dynSizep = new AstCMethodHard{
                        fl, newArrayRefp(VAccess::READ), VCMethod::DYN_SIZE, nullptr};
                    dynSizep->dtypeSetUInt32();
                    sizep = dynSizep;
                }

                AstLoop* const loopp = new AstLoop{fl};
                stmtsp->addNext(loopp);
                loopp->addStmtsp(new AstLoopTest{
                    fl, loopp, new AstLt{fl, new AstVarRef{fl, iterVarp, VAccess::READ}, sizep}});

                AstNodeExpr* const arrayReadRef = newArrayRefp(VAccess::READ);
                AstNodeExpr* atReadp;
                if (isUnpackedClassRefArray) {
                    atReadp = new AstArraySel{fl, arrayReadRef,
                                              new AstVarRef{fl, iterVarp, VAccess::READ}};
                } else {
                    atReadp = new AstCMethodHard{fl, arrayReadRef, VCMethod::ARRAY_AT,
                                                 new AstVarRef{fl, iterVarp, VAccess::READ}};
                }
                atReadp->dtypep(elemClassRefDtp);
                AstIf* const ifNonNullp = new AstIf{
                    fl, new AstNeq{fl, atReadp, new AstConst{fl, AstConst::Null{}}}, nullptr};
                loopp->addStmtsp(ifNonNullp);

                AstCStmt* const bufDeclp = new AstCStmt{fl, "char __Vn[256];\n"};
                ifNonNullp->addThensp(bufDeclp);

                // 32-bit index hex chars for SMT name formatting
                constexpr int idxWidth = 32;
                const int fmtWidth = VL_WORDS_I(idxWidth) * 8;

                for (const AstClass* cp = elemClassp; cp;
                     cp = cp->extendsp() ? cp->extendsp()->classp() : nullptr) {
                    for (AstNode* mnodep = cp->stmtsp(); mnodep; mnodep = mnodep->nextp()) {
                        AstVar* const memberVarp = VN_CAST(mnodep, Var);
                        if (!memberVarp || !memberVarp->rand().isRandomizable()) continue;
                        AstNodeDType* const memberDtp = memberVarp->dtypep()->skipRefp();
                        if (VN_IS(memberDtp, ClassRefDType) || memberDtp->isNonPackedArray())
                            continue;
                        const int memberWidth = memberDtp->width();

                        AstCStmt* const fmtp = new AstCStmt{fl};
                        fmtp->add("VL_SNPRINTF(__Vn, sizeof(__Vn), \"" + smtName + ".%0"
                                  + std::to_string(fmtWidth) + "x." + memberVarp->name()
                                  + "\", (unsigned)");
                        fmtp->add(new AstVarRef{fl, iterVarp, VAccess::READ});
                        fmtp->add(");\n");
                        ifNonNullp->addThensp(fmtp);

                        AstNodeExpr* const arrayWrRef = newArrayRefp(VAccess::WRITE);
                        AstNodeExpr* atWritep;
                        if (isUnpackedClassRefArray) {
                            atWritep = new AstArraySel{fl, arrayWrRef,
                                                       new AstVarRef{fl, iterVarp, VAccess::READ}};
                        } else {
                            atWritep
                                = new AstCMethodHard{fl, arrayWrRef, VCMethod::ARRAY_AT_WRITE,
                                                     new AstVarRef{fl, iterVarp, VAccess::READ}};
                        }
                        atWritep->dtypep(elemClassRefDtp);
                        AstMemberSel* const memberSelp
                            = new AstMemberSel{fl, atWritep, memberVarp};

                        AstCMethodHard* const writeVarp = new AstCMethodHard{
                            fl,
                            new AstVarRef{fl, VN_AS(m_genp->user2p(), NodeModule), m_genp,
                                          VAccess::READWRITE},
                            VCMethod::RANDOMIZER_WRITE_VAR};
                        writeVarp->dtypeSetVoid();
                        writeVarp->addPinsp(memberSelp);
                        writeVarp->addPinsp(new AstConst{fl, AstConst::Unsized64{},
                                                         static_cast<uint64_t>(memberWidth)});
                        AstCExpr* const nameRefp = new AstCExpr{fl, AstCExpr::Pure{}, "__Vn", 0};
                        nameRefp->dtypep(varp->dtypep());
                        writeVarp->addPinsp(nameRefp);
                        writeVarp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, 0ULL});
                        ifNonNullp->addThensp(writeVarp->makeStmt());
                    }
                }

                loopp->addStmtsp(
                    new AstAssign{fl, new AstVarRef{fl, iterVarp, VAccess::WRITE},
                                  new AstAdd{fl, new AstConst{fl, 1},
                                             new AstVarRef{fl, iterVarp, VAccess::READ}}});

                AstBegin* const beginp = new AstBegin{fl, "", stmtsp, true};
                if (!memberselp) varp->user3(true);
                AstNodeFTask* initTaskp = m_inlineInitTaskp;
                if (!initTaskp && memberselp) initTaskp = m_memberselInitTaskp;
                if (!initTaskp) {
                    initTaskp = VN_AS(m_memberMap.findMember(varClassp, "new"), NodeFTask);
                    UASSERT_OBJ(initTaskp, varClassp, "No new() in class");
                }
                initTaskp->addStmtsp(beginp);
                if (memberselp) VL_DO_DANGLING(pushDeletep(memberselp), memberselp);
            } else {
                AstCMethodHard* const methodp = new AstCMethodHard{
                    varp->fileline(),
                    new AstVarRef{varp->fileline(), VN_AS(m_genp->user2p(), NodeModule), m_genp,
                                  VAccess::READWRITE},
                    VCMethod::RANDOMIZER_WRITE_VAR};
                uint32_t unpackedDims = 0;
                if (varp->dtypep()->isNonPackedArray()) {
                    unpackedDims = varp->dtypep()->dimensions(false).second;
                }
                if (VN_IS(varp->dtypeSkipRefp(), StructDType)
                    && !VN_AS(varp->dtypeSkipRefp(), StructDType)->packed()) {
                    markStructConstrainedRandRecurse(varp->dtypeSkipRefp());
                    unpackedDims = 1;
                }
                methodp->dtypeSetVoid();
                AstNodeModule* classp;
                if (memberselp) {
                    // For memberselp, find the root varref to get the class
                    AstNode* rootNode = memberselp->fromp();
                    while (AstMemberSel* nestedMemberSel = VN_CAST(rootNode, MemberSel)) {
                        rootNode = nestedMemberSel->fromp();
                    }
                    if (AstNodeVarRef* rootVarRef = VN_CAST(rootNode, NodeVarRef)) {
                        classp = VN_AS(rootVarRef->varp()->user2p(), NodeModule);
                    } else {
                        classp = VN_AS(memberselp->user2p(), NodeModule);
                    }
                    methodp->addPinsp(memberselp);
                } else {
                    classp = VN_AS(varp->user2p(), NodeModule);
                    AstVarRef* const varRefp
                        = new AstVarRef{varp->fileline(), classp, varp, VAccess::WRITE};
                    varRefp->classOrPackagep(classOrPackagep);
                    methodp->addPinsp(varRefp);
                }
                const size_t width = arrayElementDTypep(varp->dtypep())->width();
                methodp->addPinsp(
                    new AstConst{varp->dtypep()->fileline(), AstConst::Unsized64{}, width});
                AstNodeExpr* const varnamep = new AstCExpr{varp->fileline(), AstCExpr::Pure{},
                                                           "\"" + smtName + "\"", varp->width()};
                varnamep->dtypep(varp->dtypep());
                methodp->addPinsp(varnamep);
                methodp->addPinsp(
                    new AstConst{varp->dtypep()->fileline(), AstConst::Unsized64{}, unpackedDims});
                if (randMode.usesMode && !(isGlobalConstrained && memberselp)) {
                    methodp->addPinsp(
                        new AstConst{varp->fileline(), AstConst::Unsized64{}, randMode.index});
                }
                AstNodeFTask* initTaskp = m_inlineInitTaskp;
                if (!initTaskp) {
                    varp->user3(true);
                    if (memberselp || structSelOrCMeth) {
                        initTaskp = VN_AS(m_memberMap.findMember(classp, "randomize"), NodeFTask);
                        // Inherited rand members may belong to a base class
                        // that has no randomize(); use the caller's function
                        if (!initTaskp) initTaskp = m_memberselInitTaskp;
                        UASSERT_OBJ(initTaskp, classp, "No randomize() in class");
                    } else {
                        // Static fields can belong to an unrelated class. Register
                        // them on the solver's object, not that field's constructor.
                        AstNodeModule* const initClassp = varp->lifetime().isStatic()
                                                              ? VN_AS(m_genp->user2p(), NodeModule)
                                                              : classp;
                        initTaskp = VN_AS(m_memberMap.findMember(initClassp, "new"), NodeFTask);
                        UASSERT_OBJ(initTaskp, classp, "No new() in class");
                    }
                }
                // For globalConstrained sub-object members with rand_mode:
                // Always call write_var (keeps variable in solver for constraint
                // evaluation), but toggle disabled state so the solver skips
                // write-back when rand_mode is off.
                initTaskp->addStmtsp(methodp->makeStmt());
                if (varp->lifetime().isStatic() && randMode.usesMode) {
                    AstCMethodHard* const markp = new AstCMethodHard{
                        varp->fileline(),
                        new AstVarRef{varp->fileline(), VN_AS(m_genp->user2p(), NodeModule),
                                      m_genp, VAccess::READWRITE},
                        VCMethod::RANDOMIZER_MARK_VAR_STATIC};
                    AstNodeExpr* const namep = new AstCExpr{varp->fileline(), AstCExpr::Pure{},
                                                            "\"" + smtName + "\"", varp->width()};
                    namep->dtypep(varp->dtypep());
                    markp->addPinsp(namep);
                    markp->dtypeSetVoid();
                    initTaskp->addStmtsp(markp->makeStmt());
                }
                if (isGlobalConstrained && memberselp && randMode.usesMode) {
                    AstNodeModule* const varClassp = VN_AS(varp->user2p(), NodeModule);
                    AstVar* const subRandModeVarp = getRandModeVarFromClass(varClassp);
                    if (subRandModeVarp) {
                        AstNodeExpr* const parentAccess = memberselp->fromp()->cloneTree(false);
                        AstMemberSel* const randModeSel
                            = new AstMemberSel{varp->fileline(), parentAccess, subRandModeVarp};
                        randModeSel->dtypep(subRandModeVarp->dtypep());
                        AstCMethodHard* const atp
                            = new AstCMethodHard{varp->fileline(), randModeSel, VCMethod::ARRAY_AT,
                                                 new AstConst{varp->fileline(), randMode.index}};
                        atp->dtypeSetUInt32();
                        // rand_mode ON: clear disabled state
                        AstCMethodHard* const enablep = new AstCMethodHard{
                            varp->fileline(),
                            new AstVarRef{varp->fileline(), VN_AS(m_genp->user2p(), NodeModule),
                                          m_genp, VAccess::READWRITE},
                            VCMethod::RANDOMIZER_CLEAR_VAR_DISABLED};
                        enablep->dtypeSetVoid();
                        AstNodeExpr* const ennp
                            = new AstCExpr{varp->fileline(), AstCExpr::Pure{},
                                           "\"" + smtName + "\"", varp->width()};
                        ennp->dtypep(varp->dtypep());
                        enablep->addPinsp(ennp);
                        // rand_mode OFF: set disabled state
                        AstCMethodHard* const disablep = new AstCMethodHard{
                            varp->fileline(),
                            new AstVarRef{varp->fileline(), VN_AS(m_genp->user2p(), NodeModule),
                                          m_genp, VAccess::READWRITE},
                            VCMethod::RANDOMIZER_SET_VAR_DISABLED};
                        disablep->dtypeSetVoid();
                        AstNodeExpr* const disnp
                            = new AstCExpr{varp->fileline(), AstCExpr::Pure{},
                                           "\"" + smtName + "\"", varp->width()};
                        disnp->dtypep(varp->dtypep());
                        disablep->addPinsp(disnp);
                        AstIf* const ifp = new AstIf{varp->fileline(), atp, enablep->makeStmt(),
                                                     disablep->makeStmt()};
                        initTaskp->addStmtsp(ifp);
                    }
                }
                // If randc, also emit markRandc() for cyclic tracking
                if (varp->isRandC()) {
                    AstCMethodHard* const markp = new AstCMethodHard{
                        varp->fileline(),
                        new AstVarRef{varp->fileline(), VN_AS(m_genp->user2p(), NodeModule),
                                      m_genp, VAccess::READWRITE},
                        VCMethod::RANDOMIZER_MARK_RANDC};
                    markp->dtypeSetVoid();
                    AstNodeExpr* const nameExprp = new AstCExpr{
                        varp->fileline(), AstCExpr::Pure{}, "\"" + smtName + "\"", varp->width()};
                    nameExprp->dtypep(varp->dtypep());
                    markp->addPinsp(nameExprp);
                    initTaskp->addStmtsp(markp->makeStmt());
                }
            }
        } else {
            // Variable already written, clean up cloned memberselp if any
            if (memberselp) VL_DO_DANGLING(memberselp->deleteTree(), memberselp);
            // Delete nodep if it's a global constraint (not deleted yet)
            if (isGlobalConstrained && !nodep->backp()) VL_DO_DANGLING(pushDeletep(nodep), nodep);
        }
    }
    // Build a parallel popcount by repeatedly adding adjacent bit groups.
    // argp is consumed; caller must clone if reusing.
    AstNodeExpr* buildCountOnesExpansion(FileLine* fl, AstNodeExpr* argp) {
        const int argWidth = argp->width();
        AstNodeExpr* valuep = argp;
        for (int groupWidth = 1; groupWidth < argWidth; groupWidth *= 2) {
            V3Number mask{fl, argWidth, 0};
            for (int i = 0; i < argWidth; ++i) {
                if ((i % (groupWidth * 2)) < groupWidth) mask.setBit(i, 1);
            }
            AstNodeExpr* const valueClonep = valuep->cloneTreePure(false);
            AstNodeExpr* const lowp = new AstAnd{fl, valuep, new AstConst{fl, mask}};
            lowp->dtypeSetLogicSized(argWidth, VSigning::UNSIGNED);
            lowp->user1(true);
            AstNodeExpr* const shiftp
                = new AstShiftR{fl, valueClonep,
                                new AstConst{fl, AstConst::WidthedValue{}, argWidth,
                                             static_cast<uint32_t>(groupWidth)}};
            shiftp->dtypeSetLogicSized(argWidth, VSigning::UNSIGNED);
            shiftp->user1(true);
            AstNodeExpr* const highp = new AstAnd{fl, shiftp, new AstConst{fl, mask}};
            highp->dtypeSetLogicSized(argWidth, VSigning::UNSIGNED);
            highp->user1(true);
            valuep = new AstAdd{fl, lowp, highp};
            valuep->dtypeSetLogicSized(argWidth, VSigning::UNSIGNED);
            valuep->user1(true);
        }
        const int countWidth = V3Number::log2b(argWidth) + 1;
        valuep = adjustWidth(fl, valuep, countWidth, VSigning::UNSIGNED);
        valuep->user1(true);
        return valuep;
    }

    void visit(AstCountOnes* nodep) override {
        if (editFormat(nodep)) return;
        FileLine* const fl = nodep->fileline();
        const int argWidth = nodep->lhsp()->width();
        AstNodeExpr* argp = nodep->lhsp()->unlinkFrBack();
        AstNodeExpr* argCondp = nullptr;
        {
            VL_RESTORER(m_conditionp);
            m_conditionp = nullptr;
            argp = VN_AS(iterateSubtreeReturnEdits(argp), NodeExpr);
            argCondp = m_conditionp;
        }

        const auto smtConst = [&](const V3Number& num) {
            if (num.width() & 3) {
                return "#b"s + num.displayed(fl, "%"s + std::to_string(num.width()) + "b");
            }
            return "#x"s + num.displayed(fl, "%"s + std::to_string(num.width() / 4) + "h");
        };
        std::string format;
        std::string value = "%s";
        int letCount = 0;
        for (int groupWidth = 1; groupWidth < argWidth; groupWidth *= 2) {
            V3Number mask{fl, argWidth, 0};
            for (int i = 0; i < argWidth; ++i) {
                if ((i % (groupWidth * 2)) < groupWidth) mask.setBit(i, 1);
            }
            const V3Number shift{fl, argWidth, static_cast<uint32_t>(groupWidth)};
            const std::string nextValue = "__Vcount"s + std::to_string(groupWidth);
            format += "(let ((" + nextValue + " (bvadd (bvand " + value + " " + smtConst(mask)
                      + ") (bvand (bvlshr " + value + " " + smtConst(shift) + ") " + smtConst(mask)
                      + ")))) ";
            value = nextValue;
            ++letCount;
        }
        const int countWidth = V3Number::log2b(argWidth) + 1;
        if (countWidth < argWidth) {
            value = "((_ extract "s + std::to_string(countWidth - 1) + " 0) " + value + ")";
        }
        if (nodep->width() > countWidth) {
            value = "((_ zero_extend "s + std::to_string(nodep->width() - countWidth) + ") "
                    + value + ")";
        } else if (nodep->width() < countWidth) {
            value = "((_ extract "s + std::to_string(nodep->width() - 1) + " 0) " + value + ")";
        }
        format += value + std::string(letCount, ')');

        AstNodeExpr* argsp = wrapWithCond(argp, argCondp, argWidth);
        if (letCount > 0) {
            AstNodeExpr* const secondArgp = argsp->cloneTreePure(false);
            argsp = AstNode::addNext(argsp, secondArgp);
        }
        AstSFormatF* const newp = new AstSFormatF{fl, format, false, argsp};
        nodep->replaceWith(newp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstRedXor* nodep) override {
        if (editFormat(nodep)) return;

        // Build popcount expansion: (extract x 1 1) ^ (extract x 2 2) ^ ...
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();

        AstNodeExpr* redxorp = new AstSel{fl, argp, 0, 1};
        redxorp->user1(true);
        for (int i = 1; i < argp->width(); i++) {
            AstSel* const selp = new AstSel{fl, argp->cloneTreePure(false), i, 1};
            selp->user1(true);

            redxorp = new AstXor{fl, redxorp, selp};
            redxorp->user1(true);
        }

        nodep->replaceWith(redxorp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(redxorp);
    }
    void visit(AstRedAnd* nodep) override {
        if (editFormat(nodep)) return;
        // Convert to (~x == 0)
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const V3Number numZero{fl, argp->width(), 0};
        AstNodeExpr* const negp = new AstNot{fl, argp};
        negp->user1(true);
        AstNodeExpr* const eqp = new AstEq{fl, negp, new AstConst{fl, numZero}};
        eqp->user1(true);
        nodep->replaceWith(eqp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(eqp);
    }
    void visit(AstRedOr* nodep) override {
        if (editFormat(nodep)) return;
        // Convert to (x != 0)
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const V3Number numZero{fl, argp->width(), 0};
        AstNodeExpr* const neqp = new AstNeq{fl, argp, new AstConst{fl, numZero}};
        neqp->user1(true);
        nodep->replaceWith(neqp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(neqp);
    }
    void visit(AstOneHot* nodep) override {
        if (editFormat(nodep)) return;
        // $onehot(x) = (x != 0) && ((x & (x-1)) == 0)
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const int w = argp->width();

        const V3Number numZero{fl, w, 0};
        AstNeq* const neZerop
            = new AstNeq{fl, argp->cloneTreePure(false), new AstConst{fl, numZero}};
        neZerop->user1(true);

        const V3Number numOne{fl, w, 1};
        AstSub* const subp = new AstSub{fl, argp->cloneTreePure(false), new AstConst{fl, numOne}};
        subp->dtypeFrom(argp);
        subp->user1(true);

        AstAnd* const andp = new AstAnd{fl, argp, subp};
        andp->dtypeFrom(argp);
        andp->user1(true);

        const V3Number numZero2{fl, w, 0};
        AstEq* const eqZerop = new AstEq{fl, andp, new AstConst{fl, numZero2}};
        eqZerop->user1(true);

        AstLogAnd* const resultp = new AstLogAnd{fl, neZerop, eqZerop};
        resultp->user1(true);

        nodep->replaceWith(resultp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(resultp);
    }
    void visit(AstOneHot0* nodep) override {
        if (editFormat(nodep)) return;
        // $onehot0(x) = (x & (x-1)) == 0
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const int w = argp->width();

        const V3Number numOne{fl, w, 1};
        AstSub* const subp = new AstSub{fl, argp->cloneTreePure(false), new AstConst{fl, numOne}};
        subp->dtypeFrom(argp);
        subp->user1(true);

        AstAnd* const andp = new AstAnd{fl, argp, subp};
        andp->dtypeFrom(argp);
        andp->user1(true);

        const V3Number numZero{fl, w, 0};
        AstEq* const eqp = new AstEq{fl, andp, new AstConst{fl, numZero}};
        eqp->user1(true);

        nodep->replaceWith(eqp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(eqp);
    }
    void visit(AstCountBits* nodep) override {
        if (editFormat(nodep)) return;
        FileLine* const fl = nodep->fileline();

        bool countOnes = false;
        bool countZeros = false;
        for (uint8_t i = 0; i < nodep->controlCount(); ++i) {
            AstNodeExpr* const ctrlp = nodep->controlp(i);
            const AstConst* const cp = VN_CAST(ctrlp, Const);
            if (!cp) {
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: non-constant control in $countbits inside constraint");
                AstConst* const zerop
                    = new AstConst{fl, AstConst::WidthedValue{}, nodep->width(), 0U};
                nodep->replaceWith(zerop);
                VL_DO_DANGLING(nodep->deleteTree(), nodep);
                return;
            }
            if (cp->num().bitIs1(0) && !countOnes)
                countOnes = true;
            else if (cp->num().bitIs0(0) && !countZeros)
                countZeros = true;
        }

        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const int argWidth = argp->width();
        AstNodeExpr* sump = nullptr;
        if (countOnes && countZeros) {
            // ones + zeros = width for 2-state types
            sump = new AstConst{fl, AstConst::WidthedValue{}, nodep->width(), (uint32_t)argWidth};
            VL_DO_DANGLING(argp->deleteTree(), argp);
        } else if (countOnes) {
            sump = buildCountOnesExpansion(fl, argp);
        } else if (countZeros) {
            // width - countones(x)
            AstNodeExpr* const onesCountp = buildCountOnesExpansion(fl, argp);
            const V3Number widthVal{nodep, onesCountp->width(), (uint32_t)argWidth};
            sump = new AstSub{fl, new AstConst{fl, widthVal}, onesCountp};
            sump->dtypeFrom(onesCountp);
            sump->user1(true);
        } else {
            sump = new AstConst{fl, AstConst::WidthedValue{}, nodep->width(), 0U};
            VL_DO_DANGLING(argp->deleteTree(), argp);
        }

        sump = adjustWidth(fl, sump, nodep->width(), nodep->dtypep()->numeric());
        sump->user1(true);

        nodep->replaceWith(sump);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(sump);
    }
    void visit(AstCLog2* nodep) override {
        if (editFormat(nodep)) return;
        // $clog2(x): ITE chain (x<=1)?0 : (x<=2)?1 : ... : argWidth
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const argp = nodep->lhsp()->unlinkFrBack();
        const int argWidth = argp->width();
        const int resultWidth = nodep->width();

        AstNodeExpr* resultp
            = new AstConst{fl, AstConst::WidthedValue{}, resultWidth, (uint32_t)argWidth};

        for (int k = argWidth - 1; k >= 0; k--) {
            V3Number threshold{fl, argWidth, 0};
            if (k < 32)
                threshold.setLong(1ULL << k);
            else
                threshold.setBit(k, 1);

            AstLte* const ltep
                = new AstLte{fl, argp->cloneTreePure(false), new AstConst{fl, threshold}};
            ltep->user1(true);

            AstConst* const valuep
                = new AstConst{fl, AstConst::WidthedValue{}, resultWidth, (uint32_t)k};

            resultp = new AstCond{fl, ltep, valuep, resultp};
            resultp->dtypeChgWidthSigned(resultWidth, resultWidth, VSigning::SIGNED);
            resultp->user1(true);
        }

        VL_DO_DANGLING(argp->deleteTree(), argp);
        nodep->replaceWith(resultp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterate(resultp);
    }
    void handlePow(AstNodeBiop* nodep) {
        if (AstConst* const exponentp = VN_CAST(nodep->rhsp(), Const)) {
            FileLine* const fl = nodep->fileline();
            AstNodeExpr* const basep = nodep->lhsp();
            const V3Number numOne{nodep, basep->width(), 1};
            AstNodeExpr* powerp = new AstConst{fl, numOne};
            const bool baseSigned = VN_IS(nodep, PowSS) || VN_IS(nodep, PowSU);
            const int32_t exponent = baseSigned ? exponentp->toSInt() : exponentp->toUInt();
            if (exponent > 0) {
                for (int32_t i = 0; i < exponent; i++) {
                    if (baseSigned) {
                        powerp = new AstMulS{fl, powerp, basep->cloneTreePure(false)};
                    } else {
                        powerp = new AstMul{fl, powerp, basep->cloneTreePure(false)};
                    }
                    powerp->user1(true);
                }
            } else if (exponent < 0) {
                // Limit chain of divisions to max 2, because operations are on integers.
                // Two divisions are needed to preserve the sign.
                if (baseSigned) {
                    powerp = new AstDivS{fl, powerp, basep->cloneTreePure(false)};
                    powerp->user1(true);
                    powerp = new AstDivS{fl, powerp, basep->cloneTreePure(false)};
                    powerp->user1(true);
                } else {
                    powerp = new AstDiv{fl, powerp, basep->cloneTreePure(false)};
                    powerp->user1(true);
                }
            }
            nodep->replaceWith(powerp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            iterate(powerp);
        } else if (const AstConst* const basep = VN_CAST(nodep->lhsp(), Const)) {
            if (basep->num().toUInt() == 2) {
                // Non-constant exponent, base == 2: transform to shift-based SMT expression.
                // AstPow/AstPowSU (unsigned exponent): 2**n -> 1<<n
                // AstPowSS/AstPowUS (signed exponent): 2**n -> n>=0 ? 1<<n : 0
                // IEEE 1800-2023 ss11.4.3: integer base with negative exponent gives 0,
                // which ShiftL cannot represent; use SMT ite (AstCond -> bvsge + bvshl).
                FileLine* const fl = nodep->fileline();
                AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
                const int width = nodep->width();
                const bool rhsDependent = rhsp->user1();
                AstConst* const onep = new AstConst{fl, AstConst::WidthedValue{}, width, 1};
                AstShiftL* const shiftp = new AstShiftL{fl, onep, rhsp, width};
                shiftp->dtypeFrom(nodep);
                shiftp->user1(rhsDependent);
                AstNodeExpr* resultp = shiftp;
                if (VN_IS(nodep, PowSS) || VN_IS(nodep, PowUS)) {
                    // Signed exponent: guard 1<<n with n>=0 check
                    AstNodeExpr* const nClonep = rhsp->cloneTreePure(false);
                    nClonep->user1(rhsDependent);
                    AstConst* const zeroNp
                        = new AstConst{fl, AstConst::WidthedValue{}, rhsp->width(), 0};
                    AstGteS* const condp = new AstGteS{fl, nClonep, zeroNp};
                    condp->user1(rhsDependent);
                    AstConst* const zeroRp = new AstConst{fl, AstConst::WidthedValue{}, width, 0};
                    resultp = new AstCond{fl, condp, shiftp, zeroRp};
                    resultp->dtypeFrom(nodep);
                    resultp->user1(nodep->user1());
                }
                nodep->replaceWith(resultp);
                VL_DO_DANGLING(nodep->deleteTree(), nodep);
                iterate(resultp);
            } else {
                nodep->v3warn(CONSTRAINTIGN,
                              "Unsupported: Power (**) expression with non-2 base in constraint");
            }
        } else {
            nodep->v3warn(
                CONSTRAINTIGN,
                "Unsupported: Power (**) expression with non-constant exponent in constraint");
        }
    }
    void visit(AstPow* nodep) override { handlePow(nodep); }
    void visit(AstPowSS* nodep) override { handlePow(nodep); }
    void visit(AstPowSU* nodep) override { handlePow(nodep); }
    void visit(AstPowUS* nodep) override { handlePow(nodep); }
    // SMT-LIB2 shift operations (bvshl/bvlshr/bvashr) require both operands
    // to have the same bitvector width.  Preserve the SystemVerilog shift-count
    // semantics while making the widths equal.
    void handleShift(AstNodeBiop* nodep) {
        if (editFormat(nodep)) return;
        const int lhsWidth = nodep->lhsp()->width();
        const int rhsWidth = nodep->rhsp()->width();
        if (rhsWidth < lhsWidth) {
            FileLine* const fl = nodep->fileline();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            const bool rhsDependent = rhsp->user1();
            AstExtend* const extendp = new AstExtend{fl, rhsp, lhsWidth};
            extendp->user1(rhsDependent);
            nodep->rhsp(extendp);
        } else if (rhsWidth > lhsWidth) {
            FileLine* const fl = nodep->fileline();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            const bool rhsDependent = rhsp->user1();

            // Truncating a wide shift count directly is incorrect: for example, a 4-bit
            // value shifted by 32 must produce zero, not behave as a shift by zero.  Clamp
            // every count >= the LHS width to exactly that width, which has the same result
            // for left, logical-right, and arithmetic-right shifts.
            AstGte* const outOfRangep
                = new AstGte{fl, rhsp->cloneTreePure(false),
                             new AstConst{fl, AstConst::WidthedValue{}, rhsWidth,
                                          static_cast<uint32_t>(lhsWidth)}};
            outOfRangep->user1(rhsDependent);
            AstSel* const truncatedp = new AstSel{fl, rhsp, 0, lhsWidth};
            truncatedp->dtypeSetLogicSized(lhsWidth, VSigning::UNSIGNED);
            truncatedp->user1(rhsDependent);
            AstCond* const clampedp
                = new AstCond{fl, outOfRangep,
                              new AstConst{fl, AstConst::WidthedValue{}, lhsWidth,
                                           static_cast<uint32_t>(lhsWidth)},
                              truncatedp};
            clampedp->dtypeSetLogicSized(lhsWidth, VSigning::UNSIGNED);
            clampedp->user1(rhsDependent);
            nodep->rhsp(clampedp);
        }
        editSMT(nodep, nodep->lhsp(), nodep->rhsp());
    }
    void visit(AstShiftL* nodep) override { handleShift(nodep); }
    void visit(AstShiftR* nodep) override { handleShift(nodep); }
    void visit(AstShiftRS* nodep) override { handleShift(nodep); }
    void handleLogical(AstNodeBiop* nodep) {
        if (editFormat(nodep)) return;
        // Width analysis can retain nominally wide unsized constants in Boolean operands.
        // SMT logical operators require actual one-bit terms, including evaluated operands.
        nodep->lhsp(guardBool(nodep->fileline(), nodep->lhsp()->unlinkFrBack()));
        nodep->rhsp(guardBool(nodep->fileline(), nodep->rhsp()->unlinkFrBack()));
        editSMT(nodep, nodep->lhsp(), nodep->rhsp());
    }
    void visit(AstLogAnd* nodep) override { handleLogical(nodep); }
    void visit(AstLogEq* nodep) override { handleLogical(nodep); }
    void visit(AstLogIf* nodep) override { handleLogical(nodep); }
    void visit(AstLogOr* nodep) override { handleLogical(nodep); }
    void visit(AstLogNot* nodep) override {
        if (editFormat(nodep)) return;
        nodep->lhsp(guardBool(nodep->fileline(), nodep->lhsp()->unlinkFrBack()));
        editSMT(nodep, nodep->lhsp());
    }
    void visit(AstNodeBiop* nodep) override {
        if (editFormat(nodep)) return;
        editSMT(nodep, nodep->lhsp(), nodep->rhsp());
    }
    void visit(AstNodeUniop* nodep) override {
        if (editFormat(nodep)) return;
        editSMT(nodep, nodep->lhsp());
    }
    void visit(AstNodeTriop* nodep) override {
        if (editFormat(nodep)) return;
        editSMT(nodep, nodep->lhsp(), nodep->rhsp(), nodep->thsp());
    }
    void visit(AstCond* nodep) override {
        if (editFormat(nodep)) return;
        if (!nodep->condp()->user1()) {
            // Do not burden the solver if cond computable: (cond ? "then" : "else")
            iterate(nodep->thenp());
            iterate(nodep->elsep());
            UASSERT_OBJ(
                nodep->thenp()->isString() && nodep->elsep()->isString(), nodep,
                "Branches of conditional expression in constraint not converted to strings");
            nodep->dtypeSetString();
            return;
        }
        // Fall back to "(ite cond then else)"
        visit(static_cast<AstNodeTriop*>(nodep));
    }
    void visit(AstReplicate* nodep) override {
        // Biop, but RHS is harmful
        if (editFormat(nodep)) return;
        editSMT(nodep, nodep->srcp());
    }
    void visit(AstSel* nodep) override {
        if (editFormat(nodep)) return;
        if (!VN_IS(nodep->lsbp(), Const)) {
            // SMT extract indices must be numerals.  A variable-index select is
            // a logical shift followed by a fixed-width extract instead.
            FileLine* const fl = nodep->fileline();
            AstNodeExpr* const fromp = nodep->fromp()->unlinkFrBack();
            AstNodeExpr* const indexp = nodep->lsbp()->unlinkFrBack();
            AstShiftR* const shiftedp = new AstShiftR{fl, fromp, indexp};
            shiftedp->user1(true);
            AstSel* const selectedp = new AstSel{fl, shiftedp, 0, nodep->widthConst()};
            selectedp->dtypeFrom(nodep);
            selectedp->user1(true);
            nodep->replaceWith(selectedp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            iterate(selectedp);
            return;
        }
        VNRelinker handle;
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* const msbp = new AstSFormatF{
            fl, "%1d", false,
            new AstAdd{fl, nodep->lsbp()->cloneTreePure(false),
                       new AstConst{fl, static_cast<uint32_t>(nodep->widthConst() - 1)}}};
        AstNodeExpr* const lsbp
            = new AstSFormatF{fl, "%1d", false, nodep->lsbp()->unlinkFrBack(&handle)};
        handle.relink(lsbp);

        editSMT(nodep, nodep->fromp(), lsbp, msbp);
    }
    void visit(AstStructSel* nodep) override {
        if (editFormat(nodep)) return;
        VL_RESTORER(m_structSel);
        m_structSel = true;
        if (VN_IS(nodep->fromp()->dtypep()->skipRefp(), StructDType)) {
            AstNodeExpr* const fromp = nodep->fromp();
            AstStructDType* const structp = VN_AS(fromp->dtypep()->skipRefp(), StructDType);
            markConstrainedRandMember(structp, nodep->name());
            if (isRandQualifiedPath(fromp)) {
                markStructConstrainedRandRecurse(fromp->dtypep());
            } else {
                structp->markConstrainedRand(true);
            }
        }
        // Mark Random for structArray
        if (VN_IS(nodep->fromp(), ArraySel) || VN_IS(nodep->fromp(), CMethodHard)) {
            AstNodeExpr* const fromp = VN_IS(nodep->fromp(), ArraySel)
                                           ? VN_AS(nodep->fromp(), ArraySel)->fromp()
                                           : VN_AS(nodep->fromp(), CMethodHard)->fromp();
            AstStructDType* const structp
                = VN_AS(fromp->dtypep()->skipRefp()->subDTypep()->skipRefp(), StructDType);
            markConstrainedRandMember(structp, nodep->name());
            if (isRandQualifiedPath(fromp)) {
                markStructConstrainedRandRecurse(fromp->dtypep()->skipRefp()->subDTypep());
            } else {
                structp->markConstrainedRand(true);
            }
        }
        iterateChildren(nodep);
        FileLine* const fl = nodep->fileline();
        AstSFormatF* newp = nullptr;
        if (VN_AS(nodep->fromp(), SFormatF)->name() == "%s.%s") {
            newp = new AstSFormatF{fl, "%s.%s." + nodep->name(), false,
                                   VN_AS(nodep->fromp(), SFormatF)->exprsp()->cloneTreePure(true)};
            if (newp->exprsp()->nextp()->name().rfind("#x", 0) == 0)
                newp->exprsp()->nextp()->name("%x");  //  for #x%x to %x
        } else {
            newp = new AstSFormatF{fl, nodep->fromp()->name() + "." + nodep->name(), false,
                                   nullptr};
        }
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstAssocSel* nodep) override {
        if (editFormat(nodep)) return;
        FileLine* const fl = nodep->fileline();
        // Keep a pre-edit clone for the rand_mode hoist below.
        AstNodeExpr* const origp = nodep->cloneTree(false);
        AstSFormatF* newp = nullptr;
        if (VN_IS(nodep->bitp(), VarRef) && VN_AS(nodep->bitp(), VarRef)->isString()) {
            VNRelinker handle;
            AstNodeExpr* const idxp = new AstSFormatF{fl, (m_structSel ? "%32x" : "#x%32x"), false,
                                                      nodep->bitp()->unlinkFrBack(&handle)};
            handle.relink(idxp);
            newp = editSMT(nodep, nodep->fromp(), idxp);
        } else if (VN_IS(nodep->bitp(), CvtPackString)
                   && VN_IS(nodep->bitp()->dtypep(), BasicDType)) {
            AstCvtPackString* const stringp = VN_AS(nodep->bitp(), CvtPackString);
            const size_t stringSize = VN_AS(stringp->lhsp(), Const)->width();
            if (stringSize > 128) {
                stringp->v3warn(
                    CONSTRAINTIGN,
                    "Unsupported: Constrained randomization of associative array keys of "
                        << stringSize << "bits, limit is 128 bits");
            }
            VNRelinker handle;
            AstNodeExpr* const idxp = new AstSFormatF{fl, (m_structSel ? "%32x" : "#x%32x"), false,
                                                      stringp->lhsp()->unlinkFrBack(&handle)};
            handle.relink(idxp);
            newp = editSMT(nodep, nodep->fromp(), idxp);
        } else {
            if (VN_IS(nodep->bitp()->dtypep(), BasicDType)
                || (VN_IS(nodep->bitp()->dtypep(), StructDType)
                    && VN_AS(nodep->bitp()->dtypep(), StructDType)->packed())
                || VN_IS(nodep->bitp()->dtypep(), EnumDType)
                || VN_IS(nodep->bitp()->dtypep(), PackArrayDType)) {
                VNRelinker handle;
                const int actual_width = nodep->bitp()->width();
                std::string fmt;
                // Normalize to standard bit width
                if (actual_width <= 8) {
                    fmt = m_structSel ? "%2x" : "#x%2x";
                } else if (actual_width <= 16) {
                    fmt = m_structSel ? "%4x" : "#x%4x";
                } else {
                    fmt = (m_structSel ? "%" : "#x%")
                          + std::to_string(VL_WORDS_I(actual_width) * 8) + "x";
                }
                AstNodeExpr* const idxp
                    = new AstSFormatF{fl, fmt, false, nodep->bitp()->unlinkFrBack(&handle)};
                handle.relink(idxp);
                newp = editSMT(nodep, nodep->fromp(), idxp);
            } else {
                nodep->bitp()->v3error(
                    "Illegal non-integral expression or subexpression in random constraint."
                    " (IEEE 1800-2023 18.3)");
            }
        }
        if (!newp || !hoistRandModeOverSelect(newp, origp)) {
            VL_DO_DANGLING(origp->deleteTree(), origp);
        }
    }
    void visit(AstArraySel* nodep) override {
        if (editFormat(nodep)) return;
        FileLine* const fl = nodep->fileline();
        VNRelinker handle;
        // Check if index actually references a rand variable (not just user1,
        // which can be over-marked in sum/with expansion contexts)
        bool indexIsRand = false;
        nodep->bitp()->foreach([&](const AstNodeVarRef* vrefp) {
            if (vrefp->varp()->rand().isRandomizable()) indexIsRand = true;
        });
        if (indexIsRand) {
            // Index depends on rand variable -- keep as SMT symbol.
            // Array index sort is 32-bit, so zero-extend narrower indices.
            AstNodeExpr* indexp = nodep->bitp()->unlinkFrBack(&handle);
            if (indexp->width() < 32) {
                AstExtend* const extendp = new AstExtend{fl, indexp, 32};
                extendp->dtypeSetLogicSized(32, VSigning::UNSIGNED);
                extendp->user1(true);
                indexp = extendp;
            }
            handle.relink(indexp);
            editSMT(nodep, nodep->fromp(), indexp);
        } else {
            // Index is constant or non-rand -- format as hex literal.
            // Keep a pre-edit clone for the rand_mode hoist below.
            AstNodeExpr* const origp = nodep->cloneTree(false);
            AstNodeExpr* const indexp
                = new AstSFormatF{fl, "#x%8x", false, nodep->bitp()->unlinkFrBack(&handle)};
            handle.relink(indexp);
            AstSFormatF* const newp = editSMT(nodep, nodep->fromp(), indexp);
            if (!newp || !hoistRandModeOverSelect(newp, origp)) {
                VL_DO_DANGLING(origp->deleteTree(), origp);
            }
        }
    }
    // True iff exprp is an ARRAY_AT read of a class's own instance mode array.
    static bool isRandModeGate(const AstNodeExpr* exprp) {
        const AstCMethodHard* const atp = VN_CAST(exprp, CMethodHard);
        if (!atp || atp->method() != VCMethod::ARRAY_AT) return false;
        const AstVar* varp = nullptr;
        if (const AstVarRef* const refp = VN_CAST(atp->fromp(), VarRef)) {
            varp = refp->varp();
        } else if (const AstMemberSel* const mselp = VN_CAST(atp->fromp(), MemberSel)) {
            varp = mselp->varp();
        }
        if (!varp) return false;
        const AstClass* const classp = VN_CAST(varp->user2p(), Class);
        return classp && classp->user2p() == varp;
    }
    // Lift a rand_mode Cond above the (select ...) chain of a frozen array element.
    bool hoistRandModeOverSelect(AstSFormatF* newp, AstNodeExpr* origp) {
        // Only for selects yielding a non-array element (full chains)
        if (VN_IS(origp->dtypep()->skipRefp(), UnpackArrayDType)) return false;
        // Walk nested "(select %s %s)" frames down to a mode-gating AstCond
        std::vector<AstSFormatF*> frames;
        AstCond* modeCondp = nullptr;
        for (AstSFormatF* curp = newp; curp && curp->name() == "(select %s %s)";) {
            AstNodeExpr* const firstp = curp->exprsp();
            frames.push_back(curp);
            if (AstCond* const condp = VN_CAST(firstp, Cond)) {
                if (isRandModeGate(condp->condp())) modeCondp = condp;
                break;
            }
            curp = VN_CAST(firstp, SFormatF);
        }
        if (!modeCondp) return false;
        FileLine* const fl = newp->fileline();
        AstNodeExpr* const modep = modeCondp->condp()->unlinkFrBack();
        AstNodeExpr* activep = modeCondp->thenp()->unlinkFrBack();
        // Rebuild the select chain text around the SMT name, innermost first
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            AstNodeExpr* const idxFmtp = VN_AS((*it)->exprsp()->nextp(), NodeExpr);
            idxFmtp->unlinkFrBack();
            activep
                = new AstSFormatF{fl, "(select %s %s)", false, AstNode::addNext(activep, idxFmtp)};
        }
        AstCond* const hoistp = new AstCond{fl, modep, activep, getConstFormat(origp)};
        hoistp->user1(true);  // Mark as formatted
        newp->replaceWith(hoistp);
        VL_DO_DANGLING(pushDeletep(newp), newp);
        return true;
    }
    void visit(AstMemberSel* nodep) override {
        // Check if rootVar is globalConstrained
        // An unmarked member belongs to an outer object captured by an inline
        // randomize-with call.  Its current value is a constant input to this solve,
        // even when that member was declared rand in the outer object's class.
        if (nodep->user1() && nodep->varp()->rand().isRandomizable() && nodep->fromp()) {
            AstNode* rootNode = nodep->fromp();
            while (const AstMemberSel* const selp = VN_CAST(rootNode, MemberSel))
                rootNode = selp->fromp();
            if (AstArraySel* const arraySelp = VN_CAST(rootNode, ArraySel)) {
                AstNodeDType* const arrayDtp = arraySelp->fromp()->dtypep()->skipRefp();
                AstNodeDType* const elemDtp
                    = arrayDtp->subDTypep() ? arrayDtp->subDTypep()->skipRefp() : nullptr;
                if (elemDtp && VN_IS(elemDtp, ClassRefDType)) {
                    // Nested class ref arrays not yet supported
                    const bool isSimple = nodep->fromp() == rootNode
                                          && (VN_IS(arraySelp->fromp(), VarRef)
                                              || VN_IS(arraySelp->fromp(), MemberSel));
                    if (!isSimple) {
                        nodep->v3warn(
                            E_UNSUPPORTED,
                            "Unsupported: Nested array element access in global constraint");
                        return;
                    }
                    VL_RESTORER(m_structSel);
                    VL_RESTORER(m_classArraySel);
                    m_structSel = true;
                    m_classArraySel = true;
                    nodep->user1(true);
                    arraySelp->user1(true);
                    iterateChildren(nodep);
                    FileLine* const fl = nodep->fileline();
                    AstSFormatF* newp = nullptr;
                    if (AstSFormatF* const fromp = VN_CAST(nodep->fromp(), SFormatF)) {
                        if (fromp->name() == "%s.%s") {
                            newp = new AstSFormatF{fl, "%s.%s." + nodep->name(), false,
                                                   fromp->exprsp()->cloneTreePure(true)};
                        } else {
                            newp = new AstSFormatF{fl, fromp->name() + "." + nodep->name(), false,
                                                   nullptr};
                        }
                    } else {
                        newp = new AstSFormatF{fl, nodep->name(), false, nullptr};
                    }
                    nodep->replaceWith(newp);
                    VL_DO_DANGLING(pushDeletep(nodep), nodep);
                    return;
                }
            }
            if (VN_IS(rootNode, AssocSel) || VN_IS(rootNode, ArraySel)) {
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: Array element access in global constraint");
            }
            // Check if the root variable participates in global constraints
            if (const AstVarRef* const varRefp = VN_CAST(rootNode, VarRef)) {
                AstVar* const constrainedVar = varRefp->varp();
                if (constrainedVar->globalConstrained()) {
                    // Global constraint - unwrap the MemberSel
                    iterateChildren(nodep);
                    nodep->replaceWith(nodep->fromp()->unlinkFrBack());
                    VL_DO_DANGLING(nodep->deleteTree(), nodep);
                    return;
                }
            }
        }
        // Handle MemberSel references created by captureRefByThis()
        if (VN_IS(nodep->fromp(), VarRef)
            && nodep->fromp()->user1()  // Depending on a randomized variable
            && nodep->user2p()  // Pointer to containing module
            && VN_AS(nodep->user2p(), NodeModule) == nodep->varp()->user2p()) {
            // Convert to VarRef
            AstVarRef* const varRefp
                = new AstVarRef{nodep->fileline(), nodep->varp(), VAccess::READ};
            varRefp->user1(nodep->varp()->rand().isRandomizable());
            varRefp->classOrPackagep(VN_AS(nodep->user2p(), NodeModule));
            nodep->replaceWith(varRefp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            visit(varRefp);
        } else if (nodep->user1() && VN_IS(nodep->fromp(), CMethodHard)
                   && VN_AS(nodep->fromp(), CMethodHard)->method() == VCMethod::ARRAY_AT) {
            // Class ref array element member access (e.g., items[i].val)
            AstCMethodHard* const cmethodp = VN_AS(nodep->fromp(), CMethodHard);
            AstNodeDType* const arrayDtp = cmethodp->fromp()->dtypep()->skipRefp();
            AstNodeDType* const elemDtp = arrayDtp->subDTypep()->skipRefp();
            if (VN_IS(elemDtp, ClassRefDType)) {
                VL_RESTORER(m_structSel);
                VL_RESTORER(m_classArraySel);
                m_structSel = true;
                m_classArraySel = true;
                iterateChildren(nodep);
                FileLine* const fl = nodep->fileline();
                AstSFormatF* newp = nullptr;
                if (AstSFormatF* const fromp = VN_CAST(nodep->fromp(), SFormatF)) {
                    if (fromp->name() == "%s.%s") {
                        newp = new AstSFormatF{fl, "%s.%s." + nodep->name(), false,
                                               fromp->exprsp()->cloneTreePure(true)};
                    } else {
                        newp = new AstSFormatF{fl, fromp->name() + "." + nodep->name(), false,
                                               nullptr};
                    }
                } else {
                    newp = new AstSFormatF{fl, nodep->name(), false, nullptr};
                }
                nodep->replaceWith(newp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return;
            }
            // Not a class ref element, fall through to normal handling
            iterateChildren(nodep);
            nodep->replaceWith(nodep->fromp()->unlinkFrBack());
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        } else if (nodep->user1()) {
            iterateChildren(nodep);
            nodep->replaceWith(nodep->fromp()->unlinkFrBack());
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        } else {
            editFormat(nodep);
        }
    }
    void visit(AstSFormatF* nodep) override {}
    void visit(AstStmtExpr* nodep) override {}
    void visit(AstCStmt* nodep) override {}
    void visit(AstIf* nodep) override {
        // Hoisted runtime-conditional disable_soft statements parked in the
        // constraint-items list by the pre-pass; already fully lowered.
    }
    // True if the branch list contains a soft constraint expression at any
    // ConstraintIf nesting depth (e.g. a dist bucket pick).  Foreach bodies
    // are not descended into: their softs are baked into the per-element
    // SMT string by the m_wantSingle path regardless.
    static bool branchHasSoft(const AstNode* itemsp) {
        for (const AstNode* ip = itemsp; ip; ip = ip->nextp()) {
            if (const AstConstraintExpr* const cep = VN_CAST(ip, ConstraintExpr)) {
                if (cep->isSoft()) return true;
            } else if (const AstConstraintIf* const ifp = VN_CAST(ip, ConstraintIf)) {
                if (branchHasSoft(ifp->thensp()) || branchHasSoft(ifp->elsesp())) return true;
            }
        }
        return false;
    }
    // cloneTreePure() drops user marks, so the rand-dependence user1 marks
    // set by RandomizeMarkVisitor would be lost on clones; copy them onto the
    // structurally identical clone.  editFormat/editSMT rely on user1 to
    // choose symbolic vs runtime emission, and a runtime-emitted guard would
    // be evaluated with the pre-solve values of the rand variables it
    // references.
    static AstNodeExpr* cloneTreeMarked(AstNodeExpr* origp) {
        AstNodeExpr* const clonep = origp->cloneTreePure(false);
        copyUser1(clonep, origp);
        return clonep;
    }
    static void copyUser1(AstNode* clonep, AstNode* origp) {
        if (!origp) return;
        UASSERT_OBJ(clonep, origp, "clone structure mismatch");
        if (origp->user1()) clonep->user1(origp->user1());
        copyUser1(clonep->op1p(), origp->op1p());
        copyUser1(clonep->op2p(), origp->op2p());
        copyUser1(clonep->op3p(), origp->op3p());
        copyUser1(clonep->op4p(), origp->op4p());
        copyUser1(clonep->nextp(), origp->nextp());
    }
    // user1 from children for a newly built expression (same rule as
    // RandomizeMarkVisitor's visit(AstNodeExpr*))
    static void markFromChildren(AstNodeExpr* nodep) {
        nodep->user1((nodep->op1p() && nodep->op1p()->user1())
                     || (nodep->op2p() && nodep->op2p()->user1())
                     || (nodep->op3p() && nodep->op3p()->user1())
                     || (nodep->op4p() && nodep->op4p()->user1()));
    }
    // Guard conjuncts are ANDed into 1-bit SMT terms.  A wider cond (e.g. the
    // 32-bit rand_mode gate read that gateFrozenDist() wraps around a dist
    // bucket chain) would be emitted by editFormat as a wide "#x%x" literal
    // and break the 1-bit bvand, so normalize to a 1-bit boolean.
    static AstNodeExpr* guardBool(FileLine* fl, AstNodeExpr* exprp) {
        // Already-lowered constraint predicates are strings containing one-bit SMT terms.
        if (exprp->isString() || exprp->width() == 1) return exprp;
        const V3Number numZero{fl, exprp->width(), 0};
        AstNeq* const neqp = new AstNeq{fl, exprp, new AstConst{fl, numZero}};
        neqp->dtypeSetBit();
        markFromChildren(neqp);
        return neqp;
    }
    // Emit branch items guarded by guardTemplatep (cloned per emission, not
    // consumed).  itemsp must still be attached to its parent ConstraintIf;
    // every item is unlinked here, leaving the branch empty.  Soft items
    // (e.g. dist bucket picks) become individually
    // guarded soft constraints so the solver's soft-relaxation can drop them
    // one at a time; hard items collapse into a single guarded expression,
    // preserving the single-constraint behavior.  Without the split, a soft
    // pick baked into a hard implication makes the random pre-draw
    // mandatory, which both defeats relaxation and conflicts with the
    // pinned array sizes of the second solver pass.
    void emitGuardedItems(FileLine* fl, AstNode* itemsp, AstNodeExpr* guardTemplatep,
                          AstNode*& outStmtsp) {
        AstNode* hardsp = nullptr;
        for (AstNode *nextip, *ip = itemsp; ip; ip = nextip) {
            nextip = ip->nextp();
            if (AstConstraintExpr* const cep = VN_CAST(ip, ConstraintExpr)) {
                if (!cep->isSoft()) {
                    ip->unlinkFrBack();
                    hardsp = AstNode::addNext(hardsp, ip);
                    continue;
                }
                ip->unlinkFrBack();
                AstNodeExpr* const softExprp = editDetachedSingle(fl, ip);
                AstLogIf* const lifp
                    = new AstLogIf{fl, cloneTreeMarked(guardTemplatep), softExprp};
                lifp->dtypeSetBit();
                lifp->user1(true);  // Assume result-dependent
                AstConstraintExpr* const newCep = new AstConstraintExpr{fl, lifp};
                newCep->isSoft(true);
                outStmtsp = AstNode::addNext(outStmtsp, newCep);
            } else if (AstConstraintIf* const ifp = VN_CAST(ip, ConstraintIf)) {
                ip->unlinkFrBack();
                AstNodeExpr* const innerCondp = ifp->condp()->unlinkFrBack();
                if (ifp->thensp()) {
                    AstLogAnd* const subGuardp
                        = new AstLogAnd{fl, cloneTreeMarked(guardTemplatep),
                                        guardBool(fl, cloneTreeMarked(innerCondp))};
                    markFromChildren(subGuardp);
                    emitGuardedItems(fl, ifp->thensp(), subGuardp, outStmtsp);
                    VL_DO_DANGLING(pushDeletep(subGuardp), subGuardp);
                }
                if (ifp->elsesp()) {
                    AstLogNot* const notp
                        = new AstLogNot{fl, guardBool(fl, cloneTreeMarked(innerCondp))};
                    markFromChildren(notp);
                    AstLogAnd* const elseGuardp
                        = new AstLogAnd{fl, cloneTreeMarked(guardTemplatep), notp};
                    markFromChildren(elseGuardp);
                    emitGuardedItems(fl, ifp->elsesp(), elseGuardp, outStmtsp);
                    VL_DO_DANGLING(pushDeletep(elseGuardp), elseGuardp);
                }
                VL_DO_DANGLING(pushDeletep(innerCondp), innerCondp);
                VL_DO_DANGLING(ip->deleteTree(), ip);
            } else {
                ip->unlinkFrBack();
                hardsp = AstNode::addNext(hardsp, ip);
            }
        }
        if (hardsp) {
            AstNodeExpr* const hardExprp = editSingle(fl, hardsp);
            AstLogIf* const lifp = new AstLogIf{fl, cloneTreeMarked(guardTemplatep), hardExprp};
            lifp->dtypeSetBit();
            lifp->user1(true);  // Assume result-dependent
            outStmtsp = AstNode::addNext(outStmtsp, new AstConstraintExpr{fl, lifp});
        }
    }
    void visit(AstConstraintIf* nodep) override {
        AstNodeExpr* newp = nullptr;
        FileLine* const fl = nodep->fileline();
        if (!m_wantSingle && (branchHasSoft(nodep->thensp()) || branchHasSoft(nodep->elsesp()))) {
            // Branch contains soft items (dist bucket picks): emit each soft
            // guarded individually so soft-relaxation stays per-item.
            AstNodeExpr* const condp = guardBool(fl, nodep->condp()->unlinkFrBack());
            AstNode* newStmtsp = nullptr;
            if (nodep->thensp()) { emitGuardedItems(fl, nodep->thensp(), condp, newStmtsp); }
            if (nodep->elsesp()) {
                AstLogNot* const notCondp = new AstLogNot{fl, cloneTreeMarked(condp)};
                markFromChildren(notCondp);
                emitGuardedItems(fl, nodep->elsesp(), notCondp, newStmtsp);
                VL_DO_DANGLING(pushDeletep(notCondp), notCondp);
            }
            VL_DO_DANGLING(pushDeletep(condp), condp);
            // Spliced-in ConstraintExpr nodes are visited by the enclosing
            // iterateAndNext, emitting one RANDOMIZER_HARD/SOFT call each
            if (newStmtsp) nodep->addHereThisAsNext(newStmtsp);
            nodep->unlinkFrBack();
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }
        AstNodeExpr* const thenp = editSingle(fl, nodep->thensp());
        AstNodeExpr* const elsep = editSingle(fl, nodep->elsesp());
        if (thenp && elsep) {
            newp = new AstCond{fl, nodep->condp()->unlinkFrBack(), thenp, elsep};
        } else if (thenp) {
            newp = new AstLogIf{fl, nodep->condp()->unlinkFrBack(), thenp};
        } else if (elsep) {
            newp = new AstLogIf{fl, new AstNot{fl, nodep->condp()->unlinkFrBack()}, elsep};
        }
        if (newp) {
            newp->dtypeSetBit();  // Result is boolean (prevents bare-var != 0 wrapping)
            newp->user1(true);  // Assume result-dependent
            nodep->replaceWith(new AstConstraintExpr{fl, newp});
        } else {
            nodep->unlinkFrBack();
        }
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstGenBlock* nodep) override {
        // Dubious but this is what we used to do. Does that mean no randomzie
        // methods work under a generage block?
    }
    void visit(AstBegin* nodep) override {}
    void visit(AstConstraintForeach* nodep) override {
        // Convert to plain foreach
        FileLine* const fl = nodep->fileline();
        if (nodep->bodyp()) hoistForeachSolveBefore(nodep->bodyp(), nodep);

        if (!nodep->bodyp() && !nodep->user3p()) {
            nodep->unlinkFrBack();
        } else if (m_wantSingle) {
            AstNodeExpr* const itemp = nodep->bodyp() ? editSingle(fl, nodep->bodyp()) : nullptr;
            AstCStmt* const cstmtp = new AstCStmt{fl};
            if (itemp) {
                cstmtp->add("ret += \" \";\n");
                cstmtp->add("ret += ");
                cstmtp->add(itemp);
                cstmtp->add(";");
            }
            AstNode* const bodyp = prependDistPreamble(nodep, cstmtp);
            AstCExpr* const cexprp = new AstCExpr{fl};
            cexprp->dtypeSetString();
            cexprp->add("([&]{\nstd::string ret;\n");
            cexprp->add(new AstBegin{
                fl, "", new AstForeach{fl, nodep->headerp()->unlinkFrBack(), bodyp}, true});
            cexprp->add("return ret.empty() ? \"#b1\" : \"(bvand\" + ret + \")\";\n})()");
            nodep->replaceWith(new AstSFormatF{fl, "%s", false, cexprp});
        } else {
            if (nodep->bodyp()) iterateAndNextNull(nodep->bodyp());
            AstNode* const constraintsp
                = nodep->bodyp() ? nodep->bodyp()->unlinkFrBackWithNext() : nullptr;
            AstNode* const bodyp = prependDistPreamble(nodep, constraintsp);
            nodep->replaceWith(new AstBegin{
                fl, "", new AstForeach{fl, nodep->headerp()->unlinkFrBack(), bodyp}, true});
        }
        UASSERT_OBJ(!nodep->user3p(), nodep, "Dist bucket preamble not injected into foreach");
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstConstraintBefore* nodep) override {
        // Generate solveBefore() calls for each (lhs, rhs) variable pair.
        // Do NOT iterate children -- these are variable references, not constraint expressions.
        if (AstNode* const callsp = makeSolveBeforeCalls(nodep)) nodep->addHereThisAsNext(callsp);
        VL_DO_DANGLING(nodep->unlinkFrBack()->deleteTree(), nodep);
    }
    void visit(AstConstraintUnique* nodep) override {
        if (!m_classp) {
            nodep->v3warn(CONSTRAINTIGN,
                          "Unsupported: Unique constraint in std::randomize() with {}");
            pushDeletep(nodep->unlinkFrBack());
            return;
        }

        FileLine* const fl = nodep->fileline();

        AstNodeFTask* const initTaskp = VN_AS(m_memberMap.findMember(m_classp, "new"), NodeFTask);
        UASSERT_OBJ(initTaskp, nodep, "Class has no init Task");

        AstVar* const genVarp = [](const AstClass* classp) {
            while (classp->extendsp()) classp = classp->extendsp()->classp();
            return VN_AS(classp->user3p(), Var);
        }(m_classp);

        // UASSERT_OBJ(genVarp, nodep, "No generator variable");
        if (!genVarp) {
            // This shall be substituted with an assert when it will be supported
            nodep->v3warn(CONSTRAINTIGN, "Unsupported: Unique constraint in randomize() with {}");
            pushDeletep(nodep->unlinkFrBack());
            return;
        }

        AstNodeModule* const genModp = VN_AS(genVarp->user2p(), NodeModule);
        UASSERT_OBJ(genModp, nodep, "genVarp has no NodeModule set");

        // Registration calls emitted where the unique statement stood, so they end up
        // in the constraint setup task and re-run on every randomize()
        AstNode* setupStmtsp = nullptr;
        // Under a condition the distinctness must instead become part of the guarded
        // constraint expression, which needs an element count known at verilation time
        std::vector<std::string> smtExprs;
        for (AstNode* itemp = nodep->rangesp(); itemp; itemp = itemp->nextp()) {
            if (AstVarRef* const varRefp = VN_CAST(itemp, VarRef)) {
                AstVar* const varp = varRefp->varp();
                AstNodeModule* const varModp = VN_AS(varp->user2p(), NodeModule);
                UASSERT_OBJ(varModp, nodep, "varp has no NodeModule set");
                AstNodeDType* const dtypep = varp->dtypep()->skipRefp();

                const static auto dynDTypeSupported
                    = [](const AstNodeDType* const dtypep) -> bool {
                    return VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, QueueDType)
                           || VN_IS(dtypep, AssocArrayDType);
                };

                // Establish it is an array before asking for its element type
                uint64_t elemWidth;
                uint32_t staticSize = 0;  // Element count, zero when only known at run time
                if (const AstUnpackArrayDType* const up = VN_CAST(dtypep, UnpackArrayDType)) {
                    const AstRange* const rangep = up->rangep();
                    UASSERT_OBJ(rangep && VN_IS(rangep->leftp(), Const)
                                    && VN_IS(rangep->rightp(), Const),
                                nodep, "Unpack array does not have a constant range");
                    staticSize = up->elementsConst();
                    if (staticSize > 100) {
                        nodep->v3warn(
                            CONSTRAINTIGN,
                            "Unsupported: Unique constraint on static arrays of size > 100");
                        continue;
                    }
                    elemWidth = static_cast<uint64_t>(varp->dtypep()->width());
                } else if (dynDTypeSupported(dtypep)) {
                    elemWidth = static_cast<uint64_t>(dtypep->subDTypep()->width());
                } else {
                    nodep->v3warn(CONSTRAINTIGN, "Unsupported: Unique constraint on "
                                                     << dtypep->prettyDTypeName(false));
                    continue;
                }

                // Ensure it is ONLY 1-D by checking that the element type is not an array/queue
                const AstNodeDType* const subp = dtypep->subDTypep()->skipRefp();
                if (VN_IS(subp, NodeArrayDType) || VN_IS(subp, QueueDType)
                    || VN_IS(subp, DynArrayDType) || VN_IS(subp, AssocArrayDType)
                    || VN_IS(subp, WildcardArrayDType)) {
                    nodep->v3warn(CONSTRAINTIGN,
                                  "Unsupported: Unique constraint on multidimensional arrays");
                    continue;
                }

                if (m_wantSingle && !staticSize) {
                    nodep->v3warn(CONSTRAINTIGN,
                                  "Unsupported: Unique constraint on dynamically sized array "
                                  "inside conditional constraint");
                    continue;
                }

                if (!varp->user3()) {
                    varp->user3(true);  // Solver owns it; __VBasicRand must not overwrite
                    // Convert to C string
                    AstNodeExpr* const varnamep = new AstCExpr{
                        fl, AstCExpr::Pure{}, "\"" + varp->name() + "\"", varp->width()};

                    AstCMethodHard* const writeVarCallp = new AstCMethodHard{
                        fl, new AstVarRef{fl, genModp, genVarp, VAccess::READ},
                        VCMethod::RANDOMIZER_WRITE_VAR};
                    writeVarCallp->addPinsp(new AstVarRef{fl, varModp, varp, VAccess::READ});
                    writeVarCallp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, elemWidth});
                    writeVarCallp->addPinsp(varnamep);
                    writeVarCallp->addPinsp(new AstConst{fl, 1});  // Dimension
                    const RandomizeMode randMode = {.asInt = varp->user1()};
                    if (randMode.usesMode) {
                        writeVarCallp->addPinsp(
                            new AstConst{fl, AstConst::Unsized64{}, randMode.index});
                    }
                    writeVarCallp->dtypeSetVoid();
                    initTaskp->addStmtsp(new AstStmtExpr{fl, writeVarCallp});
                }

                // A solver-sized container is resized between solve passes; joining the
                // size-constrained set gets its element table refreshed in between
                if (varp->user4p() && m_sizeConstrainedArraysp) {
                    m_sizeConstrainedArraysp->insert(varp);
                }

                if (m_wantSingle) {
                    // Fewer than two elements are trivially distinct
                    if (staticSize < 2) continue;
                    std::string exprStr = "(__Vbv (distinct";
                    for (uint32_t i = 0; i < staticSize; ++i) {
                        exprStr += " (select " + varp->name() + " #x";
                        for (int shift = 28; shift >= 0; shift -= 4) {
                            exprStr += "0123456789abcdef"[(i >> shift) & 0xf];
                        }
                        exprStr += ')';
                    }
                    smtExprs.emplace_back(exprStr + "))");
                    continue;
                }

                AstNodeExpr* const namep = new AstConst{fl, AstConst::String{}, varp->name()};
                AstCMethodHard* const randUniqueCallp
                    = new AstCMethodHard{fl, new AstVarRef{fl, genModp, genVarp, VAccess::READ},
                                         VCMethod::RANDOMIZER_UNIQUE, namep};
                randUniqueCallp->dtypep(nodep->findVoidDType());
                setupStmtsp = AstNode::addNext(setupStmtsp, new AstStmtExpr{fl, randUniqueCallp});
            }
        }
        if (m_wantSingle && !smtExprs.empty()) {
            std::string exprStr = smtExprs.front();
            if (smtExprs.size() > 1) {
                exprStr = "(bvand";
                for (const std::string& oneExprp : smtExprs) exprStr += " " + oneExprp;
                exprStr += ')';
            }
            AstSFormatF* const newp = new AstSFormatF{fl, exprStr, false, nullptr};
            nodep->replaceWith(newp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        if (setupStmtsp) nodep->addHereThisAsNext(setupStmtsp);
        nodep->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstConstraintExpr* nodep) override {
        // IEEE 1800-2023 18.5.13: 'disable soft' is a meta-level directive on
        // the constraint graph, lowered to a void RANDOMIZER_DISABLE_SOFT
        // call.  Conditional occurrences (if / foreach / implication body)
        // are rewritten by extractConditionalDisableSofts() before this
        // visitor runs, so anything we see here is unconditional.
        if (nodep->isDisableSoft()) {
            nodep->replaceWith(buildDisableSoftCallStmt(nodep));
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }
        if (m_wantSingle) {
            nodep->exprp()->foreach(
                [&](const AstNodeVarRef* vrefp) { m_uniformNestedRefs.insert(vrefp->name()); });
        }
        AstNode* uniformStmtsp = nullptr;
        if (!m_wantSingle) {
            std::set<std::string> referencedNames = std::move(m_uniformNestedRefs);
            m_uniformNestedRefs.clear();
            AstVarRef* domainVarp = nullptr;
            int popcount = -1;
            if (!nodep->isSoft()) {
                if (AstEq* const eqp = VN_CAST(nodep->exprp(), Eq)) {
                    AstNodeExpr* countArgp = nullptr;
                    AstCountBits* countp = VN_CAST(eqp->lhsp(), CountBits);
                    AstCountOnes* onesp = VN_CAST(eqp->lhsp(), CountOnes);
                    AstConst* valuep = VN_CAST(eqp->rhsp(), Const);
                    if ((!countp && !onesp) || !valuep) {
                        countp = VN_CAST(eqp->rhsp(), CountBits);
                        onesp = VN_CAST(eqp->rhsp(), CountOnes);
                        valuep = VN_CAST(eqp->lhsp(), Const);
                    }
                    bool countsOnes = false;
                    if (onesp) {
                        countArgp = onesp->lhsp();
                        countsOnes = true;
                    } else if (countp && countp->controlCount() == 1) {
                        const AstConst* const controlp = VN_CAST(countp->controlp(0), Const);
                        if (controlp && !controlp->num().isFourState()
                            && controlp->toUQuad() == 1) {
                            countArgp = countp->lhsp();
                            countsOnes = true;
                        }
                    }
                    if (countsOnes && valuep && !valuep->num().isFourState()) {
                        AstVarRef* const varp = VN_CAST(countArgp, VarRef);
                        const uint64_t value = valuep->toUQuad();
                        if (varp && varp->width() <= 64
                            && value <= static_cast<uint64_t>(varp->width())) {
                            domainVarp = varp;
                            popcount = static_cast<int>(value);
                        }
                    }
                }
            }

            // Finite domain of a single variable, as inclusive [low, high] ranges of
            // its bit patterns: "x inside {...}" with constant values and constant
            // ranges, "x == c || x ==? d ...", or a conjunction of comparisons of x
            // with constants.  A domain is only described when it is exact;
            // anything else falls back to the solver.
            AstVarRef* finiteVarp = nullptr;
            std::vector<std::pair<uint64_t, uint64_t>> finiteRanges;
            bool finiteHasRange = false;
            if (!nodep->isSoft()) {
                // Bit-pattern value of a constant compared with VARP, if it is exact
                const auto constValue
                    = [](const AstVarRef* varp, const AstNodeExpr* exprp, uint64_t& value) {
                          const AstConst* const constp = VN_CAST(exprp, Const);
                          if (!constp || constp->num().isFourState() || constp->width() > 64)
                              return false;
                          value = constp->toUQuad();
                          if (constp->width() == varp->width()) return true;
                          // A wider or narrower constant is only exact for unsigned values that
                          // fit
                          if (varp->isSigned() || constp->isSigned()) return false;
                          return varp->width() >= 64 || value < (uint64_t{1} << varp->width());
                      };
                const auto maxValue = [](const AstVarRef* varp) {
                    return varp->width() >= 64 ? ~uint64_t{0} : (uint64_t{1} << varp->width()) - 1;
                };
                // A range of a signed variable is only an interval of bit patterns when
                // both bounds are non-negative
                const auto rangeOk = [](const AstVarRef* varp, uint64_t low, uint64_t high) {
                    if (low > high) return false;
                    return !varp->isSigned() || !((high >> (varp->width() - 1)) & 1U);
                };
                if (AstInside* const insidep = VN_CAST(nodep->exprp(), Inside)) {
                    finiteVarp = VN_CAST(insidep->exprp(), VarRef);
                    if (!finiteVarp || finiteVarp->width() > 64) {
                        finiteVarp = nullptr;
                    } else {
                        for (AstNodeExpr* itemp = insidep->itemsp(); itemp;
                             itemp = VN_CAST(itemp->nextp(), NodeExpr)) {
                            uint64_t low = 0;
                            uint64_t high = 0;
                            bool ok = false;
                            if (constValue(finiteVarp, itemp, low)) {
                                high = low;
                                ok = true;
                            } else if (AstInsideRange* const rangep
                                       = VN_CAST(itemp, InsideRange)) {
                                ok = constValue(finiteVarp, rangep->lhsp(), low)
                                     && constValue(finiteVarp, rangep->rhsp(), high)
                                     && rangeOk(finiteVarp, low, high);
                                finiteHasRange = true;
                            }
                            if (!ok) {
                                finiteVarp = nullptr;
                                finiteRanges.clear();
                                break;
                            }
                            finiteRanges.emplace_back(low, high);
                        }
                        if (finiteRanges.empty()) finiteVarp = nullptr;
                    }
                }
                // Interval of a variable's bit patterns allowed by a conjunction of
                // comparisons of that one variable with constants, or nothing
                const auto boundsOf = [&](AstNodeExpr* rootp, AstVarRef*& varRefp,
                                          std::pair<uint64_t, uint64_t>& range) {
                    uint64_t low = 0;
                    uint64_t high = ~uint64_t{0};
                    bool isSignedCompare = false;
                    bool lowSeen = false;
                    bool first = true;
                    AstVarRef* boundVarp = nullptr;
                    std::function<bool(AstNodeExpr*)> collect = [&](AstNodeExpr* exprp) {
                        if (AstLogAnd* const andp = VN_CAST(exprp, LogAnd)) {
                            return collect(andp->lhsp()) && collect(andp->rhsp());
                        }
                        AstNodeBiop* const biopp = VN_CAST(exprp, NodeBiop);
                        if (!biopp) return false;
                        // Normalized as "var OP const"
                        bool varLeft = true;
                        AstVarRef* varp = VN_CAST(biopp->lhsp(), VarRef);
                        AstNodeExpr* otherp = biopp->rhsp();
                        if (!varp) {
                            varp = VN_CAST(biopp->rhsp(), VarRef);
                            otherp = biopp->lhsp();
                            varLeft = false;
                        }
                        if (!varp || varp->width() > 64) return false;
                        if (boundVarp && boundVarp->name() != varp->name()) return false;
                        uint64_t value = 0;
                        if (!constValue(varp, otherp, value)) return false;
                        enum { GE, GT, LE, LT, EQ } op;
                        if (VN_IS(exprp, Gte) || VN_IS(exprp, GteS)) {
                            op = varLeft ? GE : LE;
                        } else if (VN_IS(exprp, Gt) || VN_IS(exprp, GtS)) {
                            op = varLeft ? GT : LT;
                        } else if (VN_IS(exprp, Lte) || VN_IS(exprp, LteS)) {
                            op = varLeft ? LE : GE;
                        } else if (VN_IS(exprp, Lt) || VN_IS(exprp, LtS)) {
                            op = varLeft ? LT : GT;
                        } else if (VN_IS(exprp, Eq) || VN_IS(exprp, EqWild)) {
                            op = EQ;
                        } else {
                            return false;
                        }
                        const bool isSigned = VN_IS(exprp, GteS) || VN_IS(exprp, GtS)
                                              || VN_IS(exprp, LteS) || VN_IS(exprp, LtS);
                        if (op != EQ) {
                            // Do not mix signed and unsigned orderings
                            if (!first && isSigned != isSignedCompare) return false;
                            isSignedCompare = isSigned;
                            first = false;
                        }
                        if (!boundVarp) high = maxValue(varp);
                        boundVarp = varp;
                        // Signed bounds must be non-negative to be intervals of bit patterns
                        if (isSigned && ((value >> (varp->width() - 1)) & 1U)) return false;
                        switch (op) {
                        case GE:
                            low = std::max(low, value);
                            lowSeen = true;
                            break;
                        case GT:
                            if (value == maxValue(varp)) return false;
                            low = std::max(low, value + 1);
                            lowSeen = true;
                            break;
                        case LE: high = std::min(high, value); break;
                        case LT:
                            if (value == 0) return false;
                            high = std::min(high, value - 1);
                            break;
                        case EQ:
                            low = std::max(low, value);
                            high = std::min(high, value);
                            lowSeen = true;
                            break;
                        }
                        return true;
                    };
                    if (!collect(rootp) || !boundVarp) return false;
                    // Signed comparisons: only the non-negative half is an interval of
                    // bit patterns, and it needs a lower bound to exclude negatives
                    if (isSignedCompare) {
                        if (!lowSeen) return false;
                        high = std::min(high, maxValue(boundVarp) >> 1);
                    }
                    if (low > high) return false;
                    if (varRefp && varRefp->name() != boundVarp->name()) return false;
                    varRefp = boundVarp;
                    range = std::make_pair(low, high);
                    return true;
                };
                if (!finiteVarp) {
                    // Disjunction of terms on one variable, each an equality with a
                    // constant or a conjunction of bounds (how "inside" lists with
                    // ranges are lowered), or a single such term
                    finiteRanges.clear();
                    finiteHasRange = false;
                    std::function<bool(AstNodeExpr*)> collectTerms = [&](AstNodeExpr* exprp) {
                        if (AstLogOr* const orp = VN_CAST(exprp, LogOr)) {
                            return collectTerms(orp->lhsp()) && collectTerms(orp->rhsp());
                        }
                        std::pair<uint64_t, uint64_t> range;
                        if (!boundsOf(exprp, finiteVarp, range)) return false;
                        // A pure value list keeps the original value-list form
                        if (range.first != range.second
                            || (!VN_IS(exprp, EqWild) && !VN_IS(exprp, Eq))) {
                            finiteHasRange = true;
                        }
                        finiteRanges.push_back(range);
                        return true;
                    };
                    if (!collectTerms(nodep->exprp()) || finiteRanges.empty()) {
                        finiteVarp = nullptr;
                        finiteRanges.clear();
                        finiteHasRange = false;
                    }
                }
            }

            AstNodeModule* const genModp = VN_AS(m_genp->user2p(), NodeModule);
            if (domainVarp) {
                FileLine* const fl = nodep->fileline();
                AstCMethodHard* const callp = new AstCMethodHard{
                    fl, new AstVarRef{fl, genModp, m_genp, VAccess::READWRITE},
                    VCMethod::RANDOMIZER_UNIFORM_POPCOUNT};
                callp->dtypeSetVoid();
                callp->addPinsp(new AstConst{fl, AstConst::String{}, domainVarp->name()});
                callp->addPinsp(new AstConst{fl, static_cast<uint32_t>(domainVarp->width())});
                callp->addPinsp(new AstConst{fl, static_cast<uint32_t>(popcount)});
                uniformStmtsp = callp->makeStmt();
            } else if (finiteVarp) {
                FileLine* const fl = nodep->fileline();
                bool first = true;
                for (const auto& range : finiteRanges) {
                    // Constant values keep the original value-list form; ranges are
                    // sampled over the union of all items
                    const bool isValue = range.first == range.second && !finiteHasRange;
                    AstCMethodHard* const callp = new AstCMethodHard{
                        fl, new AstVarRef{fl, genModp, m_genp, VAccess::READWRITE},
                        isValue ? VCMethod::RANDOMIZER_UNIFORM_VALUE
                                : VCMethod::RANDOMIZER_UNIFORM_RANGE};
                    callp->dtypeSetVoid();
                    callp->addPinsp(new AstConst{fl, AstConst::String{}, finiteVarp->name()});
                    callp->addPinsp(new AstConst{fl, static_cast<uint32_t>(finiteVarp->width())});
                    callp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, range.first});
                    if (!isValue) {
                        callp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, range.second});
                    }
                    callp->addPinsp(new AstConst{fl, static_cast<uint32_t>(first)});
                    uniformStmtsp = AstNode::addNext(uniformStmtsp, callp->makeStmt());
                    first = false;
                }
            } else {
                nodep->exprp()->foreach(
                    [&](const AstNodeVarRef* vrefp) { referencedNames.insert(vrefp->name()); });
            }
            for (const std::string& name : referencedNames) {
                FileLine* const fl = nodep->fileline();
                AstCMethodHard* const callp = new AstCMethodHard{
                    fl, new AstVarRef{fl, genModp, m_genp, VAccess::READWRITE},
                    VCMethod::RANDOMIZER_BLOCK_UNIFORM,
                    new AstConst{fl, AstConst::String{}, name}};
                callp->dtypeSetVoid();
                uniformStmtsp = AstNode::addNext(uniformStmtsp, callp->makeStmt());
            }
        }
        // IEEE 1800-2023 18.5.1: A bare expression used as a constraint is
        // implicitly treated as "expr != 0" when wider than 1 bit.
        // Must wrap before iterateChildren, which converts to SMT format.
        {
            AstNodeExpr* const exprp = nodep->exprp();
            if (exprp->width() > 1) {
                FileLine* const fl = exprp->fileline();
                const V3Number numZero{fl, exprp->width(), 0};
                AstNodeExpr* const neqp
                    = new AstNeq{fl, exprp->unlinkFrBack(), new AstConst{fl, numZero}};
                neqp->user1(true);  // Mark as rand-dependent for SMT path
                nodep->exprp(neqp);
            }
        }
        iterateChildren(nodep);
        if (m_wantSingle) {
            nodep->replaceWith(nodep->exprp()->unlinkFrBack());
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }
        // Emit as soft or hard constraint per IEEE 1800-2023 18.5.13
        const VCMethod method
            = nodep->isSoft() ? VCMethod::RANDOMIZER_SOFT : VCMethod::RANDOMIZER_HARD;
        AstCMethodHard* const callp = new AstCMethodHard{
            nodep->fileline(),
            new AstVarRef{nodep->fileline(), VN_AS(m_genp->user2p(), NodeModule), m_genp,
                          VAccess::READWRITE},
            method, nodep->exprp()->unlinkFrBack()};
        callp->dtypeSetVoid();
        // Pass filename, lineno, and source as separate arguments
        // This allows EmitC to call protect() on filename, similar to VL_STOP
        // Add filename parameter
        callp->addPinsp(new AstCExpr{nodep->fileline(), AstCExpr::Pure{},
                                     "\"" + nodep->fileline()->filename() + "\""});
        // Add line number parameter
        const uint32_t lineno = static_cast<uint32_t>(nodep->fileline()->lineno());
        callp->addPinsp(new AstConst{nodep->fileline(), lineno});
        // Add source text parameter (empty if --protect-ids to avoid source leakage)
        std::string prettyText;
        if (!v3Global.opt.protectIds()) {
            prettyText = nodep->fileline()->prettySource();
            size_t pos = 0;
            while ((pos = prettyText.find('"', pos)) != std::string::npos) {
                prettyText.insert(pos, "\\");
                pos += std::strlen("\\\"");
            }
        }
        callp->addPinsp(
            new AstCExpr{nodep->fileline(), AstCExpr::Pure{}, "\"" + prettyText + "\""});
        if (uniformStmtsp) nodep->addHereThisAsNext(uniformStmtsp);
        nodep->replaceWith(callp->makeStmt());
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstCMethodHard* nodep) override {
        if (editFormat(nodep)) return;
        FileLine* const fl = nodep->fileline();

        if (nodep->method() == VCMethod::ARRAY_AT && nodep->fromp()->user1()) {
            // Queue/dynamic element: pre-edit clone for the rand_mode hoist, non-rand index only.
            bool indexIsRand = false;
            if (nodep->pinsp()) {
                nodep->pinsp()->foreach([&](const AstNodeVarRef* vrefp) {
                    if (vrefp->varp()->rand().isRandomizable()) indexIsRand = true;
                });
            }
            AstNodeExpr* const origp = indexIsRand ? nullptr : nodep->cloneTree(false);
            AstCMethodHard* const sizep
                = m_structSel ? new AstCMethodHard{fl, nodep->fromp()->cloneTreePure(false),
                                                   VCMethod::DYN_SIZE}
                              : nullptr;
            AstNodeExpr* const originalPinp = nodep->pinsp();
            iterateChildren(nodep);
            AstNodeExpr* const pinp = nodep->pinsp()->unlinkFrBack();
            if (VN_IS(pinp, SFormatF) && m_structSel)
                VN_AS(pinp, SFormatF)->name(m_classArraySel ? "%08x" : "%x");
            AstSFormatF* newp;
            if (m_structSel) {
                AstNodeExpr* const argsp = AstNode::addNext(nodep->fromp()->unlinkFrBack(), pinp);
                sizep->dtypeSetInt();
                AstLogAnd* const condp = new AstLogAnd{
                    fl,
                    new AstLteS{
                        fl, new AstConst{fl, AstConst::WidthedValue{}, originalPinp->width(), 0},
                        originalPinp->cloneTreePure(false)},
                    new AstLtS{fl, originalPinp->cloneTreePure(false), sizep}};
                m_conditionp = m_conditionp ? new AstLogAnd{fl, m_conditionp, condp} : condp;
                newp = new AstSFormatF{fl, "%s.%s", false, argsp};
            } else {
                newp = createSolverArrDerefp(fl, nodep->fromp()->unlinkFrBack(), pinp);
            }
            nodep->replaceWith(newp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            if (origp && !hoistRandModeOverSelect(newp, origp)) {
                VL_DO_DANGLING(origp->deleteTree(), origp);
            }
            return;
        }

        if (nodep->method() == VCMethod::ARRAY_INSIDE) {
            const bool randArr = nodep->fromp()->user1();

            AstVar* const newVarp
                = new AstVar{fl, VVarType::BLOCKTEMP, "__Vinside", nodep->findIntDType()};
            AstNodeExpr* const idxRefp = new AstVarRef{nodep->fileline(), newVarp, VAccess::READ};
            AstForeachHeader* const headerp
                = new AstForeachHeader{fl, nodep->fromp()->cloneTreePure(false), newVarp};
            AstNodeExpr* const selp = newSel(nodep->fileline(), nodep->fromp(), idxRefp);
            selp->user1(randArr);
            AstNode* const itemp = new AstEq{fl, selp, nodep->pinsp()->unlinkFrBack()};
            itemp->user1(true);

            AstCStmt* const cstmtp = new AstCStmt{fl};
            cstmtp->add("ret += \" \";\n");
            cstmtp->add("ret += ");
            cstmtp->add(iterateSubtreeReturnEdits(itemp));
            cstmtp->add(";");
            AstCExpr* const cexprp = new AstCExpr{fl};
            cexprp->dtypeSetString();
            cexprp->add("([&]{\nstd::string ret;\n");
            cexprp->add(new AstBegin{fl, "", new AstForeach{fl, headerp, cstmtp}, true});
            cexprp->add("return ret.empty() ? \"#b0\" : \"(bvor\" + ret + \")\";\n})()");
            nodep->replaceWith(new AstSFormatF{fl, "%s", false, cexprp});
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }

        // Array reduction methods (sum, product, and, or, xor)
        if (nodep->method() == VCMethod::ARRAY_R_SUM
            || nodep->method() == VCMethod::ARRAY_R_PRODUCT
            || nodep->method() == VCMethod::ARRAY_R_AND || nodep->method() == VCMethod::ARRAY_R_OR
            || nodep->method() == VCMethod::ARRAY_R_XOR) {

            AstWith* const withp = nodep->withp();

            // For 'with' clause: check array size limit and item.index support
            if (withp) {
                if (AstUnpackArrayDType* const adtypep
                    = VN_CAST(nodep->fromp()->dtypep()->skipRefp(), UnpackArrayDType)) {
                    const int arraySize = adtypep->elementsConst();
                    if (arraySize > v3Global.opt.constraintArrayLimit()) {
                        nodep->v3warn(CONSTRAINTIGN,
                                      "Constraint array reduction ignored (array size "
                                          + cvtToStr(arraySize)
                                          + " exceeds --constraint-array-limit of "
                                          + cvtToStr(v3Global.opt.constraintArrayLimit())
                                          + "), treating as state");
                        nodep->user1(false);
                        if (editFormat(nodep)) return;
                        nodep->v3fatalSrc("Method not handled in constraints? " << nodep);
                        return;
                    }
                }
            }

            // For without 'with' clause: need random array for variable registration
            const bool hasRandomArray = nodep->fromp()->user1();
            if (!withp && !hasRandomArray) {
                // No 'with' clause and not a random array - can't handle
                nodep->v3warn(CONSTRAINTIGN,
                              "Unsupported: randomizing this expression, treating as state");
                nodep->user1(false);
                if (editFormat(nodep)) return;
                nodep->v3fatalSrc("Method not handled in constraints? " << nodep);
                return;
            }
            if (!VN_IS(nodep->fromp(), VarRef)) {
                // Non-dynamic subarrays and member arrays are handled in other parts of code
                nodep->v3warn(CONSTRAINTIGN, "Unsupported: Array reduction constraint on dynamic "
                                             "array inside array or struct");
                return;
            }

            // Create loop variable and header
            AstVar* const loopVarp
                = new AstVar{fl, VVarType::BLOCKTEMP, "__Vreduce", nodep->findIntDType()};
            AstForeachHeader* const headerp
                = new AstForeachHeader{fl, nodep->fromp()->cloneTreePure(false), loopVarp};

            // Determine SMT operation and compute identity elements
            const char* smtOp = nullptr;
            std::string identity;
            if (withp) {
                // For 'with' clause: use binary format, compute from result width
                const int width = nodep->dtypep()->width();
                if (nodep->method() == VCMethod::ARRAY_R_SUM) {
                    smtOp = "bvadd";
                    identity = "#b" + std::string(width, '0');
                } else if (nodep->method() == VCMethod::ARRAY_R_PRODUCT) {
                    smtOp = "bvmul";
                    identity = (width > 0) ? "#b" + std::string(width - 1, '0') + "1" : "#b0";
                } else if (nodep->method() == VCMethod::ARRAY_R_AND) {
                    smtOp = "bvand";
                    identity = "#b" + std::string(width, '1');
                } else if (nodep->method() == VCMethod::ARRAY_R_OR) {
                    smtOp = "bvor";
                    identity = "#b" + std::string(width, '0');
                } else {  // ARRAY_R_XOR
                    smtOp = "bvxor";
                    identity = "#b" + std::string(width, '0');
                }
            } else {
                // For without 'with' clause: use hex format, compute from element width
                AstVarRef* const arrRefp = VN_CAST(nodep->fromp(), VarRef);
                UASSERT_OBJ(arrRefp, nodep, "Array reduction in constraint has non-VarRef source");
                AstVar* const arrVarp = arrRefp->varp();
                AstNodeDType* elemDtp = arrVarp->dtypep()->skipRefp()->subDTypep();
                const int elemWidth = elemDtp->width();
                const int hexDigits = (elemWidth + 3) / 4;

                const std::string zeroIdentity = "#x" + std::string(hexDigits, '0');
                const std::string oneIdentity = "#x" + std::string(hexDigits - 1, '0') + "1";
                const std::string allOnesIdentity = "#x" + std::string(hexDigits, 'f');

                if (nodep->method() == VCMethod::ARRAY_R_SUM) {
                    smtOp = "bvadd";
                    identity = zeroIdentity;
                } else if (nodep->method() == VCMethod::ARRAY_R_PRODUCT) {
                    smtOp = "bvmul";
                    identity = oneIdentity;
                } else if (nodep->method() == VCMethod::ARRAY_R_AND) {
                    smtOp = "bvand";
                    identity = allOnesIdentity;
                } else if (nodep->method() == VCMethod::ARRAY_R_OR) {
                    smtOp = "bvor";
                    identity = zeroIdentity;
                } else {  // ARRAY_R_XOR
                    smtOp = "bvxor";
                    identity = zeroIdentity;
                }
            }

            // Build loop body based on whether we have a 'with' clause
            AstCStmt* const cstmtp = new AstCStmt{fl};
            if (withp) {
                // With 'with' clause: evaluate expression for each element
                const bool randArr = nodep->fromp()->user1();
                AstNodeExpr* const idxRefp = new AstVarRef{fl, loopVarp, VAccess::READ};
                AstNodeExpr* const elemSelp = newSel(fl, nodep->fromp(), idxRefp);
                elemSelp->user1(randArr);

                // Get the result width for the reduction
                const int resultWidth = nodep->dtypep()->width();
                const VSigning resultSigning = nodep->dtypep()->numeric();

                AstNode* perElemExprp = withp->exprp()->cloneTreePure(false);
                if (AstLambdaArgRef* const rootRefp = VN_CAST(perElemExprp, LambdaArgRef)) {
                    if (rootRefp->index()) {
                        // item.index at root -> replace with loop variable, adjust width
                        AstVarRef* const loopRef = new AstVarRef{fl, loopVarp, VAccess::READ};
                        perElemExprp = adjustWidth(fl, loopRef, resultWidth, resultSigning);
                    } else {
                        // item at root -> replace with array element
                        perElemExprp = elemSelp->cloneTreePure(false);
                    }
                    VL_DO_DANGLING(rootRefp->deleteTree(), rootRefp);
                } else {
                    perElemExprp->foreach([&](AstLambdaArgRef* refp) {
                        if (refp->index()) {
                            // item.index -> replace with loop variable, adjust width
                            AstVarRef* loopRef = new AstVarRef{fl, loopVarp, VAccess::READ};
                            AstNode* const replacement
                                = adjustWidth(fl, loopRef, resultWidth, resultSigning);
                            refp->replaceWith(replacement);
                        } else {
                            // item -> replace with array element
                            refp->replaceWith(elemSelp->cloneTreePure(false));
                        }
                        VL_DO_DANGLING(pushDeletep(refp), refp);
                    });
                }
                VL_DO_DANGLING(elemSelp->deleteTree(), elemSelp);

                perElemExprp->foreach([&](AstNode* nodep) {
                    // Don't mark loop variable references as randomizable
                    if (!VN_IS(nodep, Const)) {
                        if (AstNodeVarRef* const vrefp = VN_CAST(nodep, NodeVarRef)) {
                            if (vrefp->varp() != loopVarp) nodep->user1(true);
                        } else {
                            nodep->user1(true);
                        }
                    }
                });

                cstmtp->add("ret = \"(" + std::string(smtOp) + " \" + ret + \" \";\n");
                cstmtp->add("ret += ");
                cstmtp->add(iterateSubtreeReturnEdits(perElemExprp));
                cstmtp->add(";\n");
                cstmtp->add("ret += \")\";\n");
            } else {
                // Without 'with' clause: register each element as solver variable
                AstVarRef* const arrRefp = VN_CAST(nodep->fromp(), VarRef);
                AstVar* const arrVarp = arrRefp->varp();
                const std::string smtArrayName = arrVarp->name();
                AstNodeDType* elemDtp = arrVarp->dtypep()->skipRefp()->subDTypep();
                const int elemWidth = elemDtp->width();
                AstNodeModule* const arrModulep = VN_AS(arrVarp->user2p(), NodeModule);
                AstNodeModule* const genModulep = VN_AS(m_genp->user2p(), NodeModule);
                arrVarp->user3(true);

                // Add write_var call to init task
                AstNodeExpr* const arrVarNamep
                    = new AstCExpr{fl, AstCExpr::Pure{}, "\"" + smtArrayName + "\"", elemWidth};
                AstCMethodHard* const writeVarCallp
                    = new AstCMethodHard{fl, new AstVarRef{fl, genModulep, m_genp, VAccess::READ},
                                         VCMethod::RANDOMIZER_WRITE_VAR};
                writeVarCallp->addPinsp(new AstVarRef{fl, arrModulep, arrVarp, VAccess::READ});
                writeVarCallp->addPinsp(
                    new AstConst{fl, AstConst::Unsized64{}, static_cast<uint64_t>(elemWidth)});
                writeVarCallp->addPinsp(arrVarNamep);
                const uint32_t unpackedDims = arrVarp->dtypep()->dimensions(false).second;
                UASSERT_OBJ(unpackedDims == 1, arrVarp, "Array isn't 1-D");
                writeVarCallp->addPinsp(new AstConst{fl, 1});  // Dimension

                const RandomizeMode randMode = {.asInt = arrVarp->user1()};
                if (randMode.usesMode) {
                    writeVarCallp->addPinsp(
                        new AstConst{fl, AstConst::Unsized64{}, randMode.index});
                }
                writeVarCallp->dtypeSetVoid();
                AstNodeFTask* initTaskp = m_inlineInitTaskp;
                if (!initTaskp) {
                    initTaskp = VN_AS(m_memberMap.findMember(arrModulep, "new"), NodeFTask);
                    UASSERT_OBJ(initTaskp, arrModulep, "No new() in class");
                }
                initTaskp->addStmtsp(writeVarCallp->makeStmt());

                // Create solver constraints
                AstSFormatF* const idxFormatp = new AstSFormatF{
                    fl, "#x%08x", false, new AstVarRef{fl, loopVarp, VAccess::READ}};
                iterateChildren(nodep);
                AstSFormatF* const varNamep
                    = createSolverArrDerefp(fl, nodep->fromp()->unlinkFrBack(), idxFormatp);

                cstmtp->add("ret += \" \";\n");
                cstmtp->add("ret += ");
                cstmtp->add(varNamep);
                cstmtp->add(";\n");
            }

            // Build final expression
            if (withp) {
                // For 'with' clause: use lambda expression with AstCExpr
                AstCExpr* const cexprp = new AstCExpr{fl};
                cexprp->dtypeSetString();
                cexprp->add("([&]{\nstd::string ret = \"" + identity + "\";\n");
                cexprp->add(new AstBegin{fl, "", new AstForeach{fl, headerp, cstmtp}, true});
                cexprp->add("return ret;\n})()");
                nodep->replaceWith(new AstSFormatF{fl, "%s", false, cexprp});
            } else {
                // For without 'with' clause: use AstCExpr with conditional
                AstCExpr* const cexprp = new AstCExpr{fl};
                cexprp->dtypeSetString();
                cexprp->add("([&]{\nstd::string ret;\n");
                cexprp->add(new AstBegin{fl, "", new AstForeach{fl, headerp, cstmtp}, true});
                cexprp->add("return ret.empty() ? \"" + identity + "\" : \"(" + smtOp
                            + "\" + ret + \")\";\n})()");
                nodep->replaceWith(new AstSFormatF{fl, "%s", false, cexprp});
            }
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }

        // We've handled DYN_SIZE already if they should be randomized
        if (nodep->method() == VCMethod::DYN_SIZE || nodep->method() == VCMethod::ASSOC_SIZE) {
            AstNodeExpr* nodeExprp = nodep->fromp();
            // Check if it is a pure chain of MemberSel ended with VarRef
            // if not throw warning
            while (VN_IS(nodeExprp, MemberSel)) {
                nodeExprp = VN_AS(nodeExprp, MemberSel)->fromp();
            }
            if (VN_IS(nodeExprp, VarRef)) {
                nodep->replaceWith(getConstFormat(nodep->cloneTreePure(false)));
                VL_DO_DANGLING(nodep->deleteTree(), nodep);
                return;
            }
        }

        nodep->v3warn(CONSTRAINTIGN,
                      "Unsupported: randomizing this expression, treating as state");
        nodep->user1(false);

        if (editFormat(nodep)) return;
        nodep->v3fatalSrc("Method not handled in constraints? " << nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        if (editFormat(nodep)) return;

        AstFunc* const funcp = VN_CAST(nodep->taskp(), Func);
        if (!funcp) {
            // Tasks have no return value and can't appear in expressions.
            // Parser rejects this, so reaching here indicates a compiler bug.
            nodep->v3fatalSrc("Unexpected task call in constraint expression");
            return;
        }

        AstNodeExpr* const retExprp = extractReturnExpr(funcp);
        if (!retExprp) {
            nodep->v3warn(CONSTRAINTIGN,
                          "Unsupported: complex function in constraint, treating as state");
            nodep->user1(false);
            if (editFormat(nodep)) return;
            return;
        }

        // Map formal parameters to actual arguments using V3Task infrastructure
        const V3TaskConnects tconnects
            = V3Task::taskConnects(nodep, funcp->stmtsp(), nullptr, false);

        // Clone return expression, substitute params with args.
        // Track the root via a local pointer: when the root itself is a VarRef to a port
        // (e.g. body `F = d;`), the cloned root has no back pointer, so foreach's
        // replaceWith would trip the "no back" assertion -- substitute the root pointer
        // directly instead.
        AstNodeExpr* inlinedp = retExprp->cloneTreePure(false);
        for (const auto& tconnect : tconnects) {
            const AstVar* const portp = tconnect.first;
            AstArg* const argp = tconnect.second;
            if (!argp || !argp->exprp()) continue;
            if (AstVarRef* const rootRefp = VN_CAST(inlinedp, VarRef)) {
                if (rootRefp->varp() == portp) {
                    inlinedp = argp->exprp()->cloneTreePure(false);
                    VL_DO_DANGLING(rootRefp->deleteTree(), rootRefp);
                    continue;
                }
            }
            inlinedp->foreach([&](AstVarRef* refp) {
                if (refp->varp() == portp) {
                    refp->replaceWith(argp->exprp()->cloneTreePure(false));
                    VL_DO_DANGLING(refp->deleteTree(), refp);
                }
            });
        }

        inlinedp->dtypep(nodep->dtypep());
        propagateUser1InlineRecurse(inlinedp);
        nodep->replaceWith(inlinedp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterate(inlinedp);
    }
    // Skip non-constraint stmts appended to the iterating list during inline randomize-with
    void visit(AstNodeStmt* nodep) override {}
    void visit(AstNodeExpr* nodep) override {
        if (editFormat(nodep)) return;
        nodep->v3fatalSrc(
            "Visit function missing? Constraint function missing for math node: " << nodep);
    }

    // The width pass has already applied the cast semantics to the operand.  The wrapper has no
    // C++ or SMT representation of its own, so remove it after lowering the operand.
    void visit(AstCastWrap* nodep) override {
        iterateChildren(nodep);
        AstNodeExpr* const exprp = nodep->lhsp()->unlinkFrBack();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstNode* nodep) override {
        nodep->v3fatalSrc(
            "Visit function missing? Constraint function missing for node: " << nodep);
    }

    // Build the runtime statement that calls RANDOMIZER_DISABLE_SOFT on the
    // variable referenced by the given AstConstraintExpr.  Parser enforces
    // constraint_primary operand (verilog.y, IEEE 1800-2023 18.5.13).
    AstNode* buildDisableSoftCallStmt(AstConstraintExpr* nodep) {
        std::string varName;
        if (const AstNodeVarRef* const vrefp = VN_CAST(nodep->exprp(), NodeVarRef)) {
            varName = vrefp->name();
        } else if (const AstMemberSel* const mselp = VN_CAST(nodep->exprp(), MemberSel)) {
            varName = mselp->name();
        } else {
            nodep->v3fatalSrc("Unexpected expression type in disable soft");
        }
        AstCMethodHard* const callp = new AstCMethodHard{
            nodep->fileline(),
            new AstVarRef{nodep->fileline(), VN_AS(m_genp->user2p(), NodeModule), m_genp,
                          VAccess::READWRITE},
            VCMethod::RANDOMIZER_DISABLE_SOFT,
            new AstConst{nodep->fileline(), AstConst::String{}, varName}};
        callp->dtypeSetVoid();
        return callp->makeStmt();
    }

    // Pre-pass: for every AstConstraintExpr(isDisableSoft) nested inside an
    // AstConstraintIf subtree (any depth), return a list of runtime AstIf
    // statements `if (accumulated_cond) randomizer.disable_soft(var);` where
    // accumulated_cond AND-folds the enclosing then/else branch conditions.
    // The original ConstraintExpr is replaced with `1'b1` so editSingle()
    // folds the surrounding boolean cleanly.  Caller appends the returned
    // list to the constraint-items chain; that chain becomes the setup task
    // body, which runs before the solver on every randomize() call -- giving
    // disable-soft real conditional semantics per IEEE 1800-2023 18.5.13.
    AstNode* extractConditionalDisableSofts(AstNode* itemsp, AstNodeExpr* outerCondp) {
        AstNode* hoistListp = nullptr;
        for (AstNode *stmtp = itemsp, *nextp; stmtp; stmtp = nextp) {
            nextp = stmtp->nextp();
            if (AstConstraintIf* const ifp = VN_CAST(stmtp, ConstraintIf)) {
                FileLine* const fl = ifp->fileline();
                // then branch: accumulated = outer && this.cond
                AstNodeExpr* const thenCondp
                    = outerCondp ? static_cast<AstNodeExpr*>(
                                       new AstLogAnd{fl, outerCondp->cloneTreePure(false),
                                                     ifp->condp()->cloneTreePure(false)})
                                 : ifp->condp()->cloneTreePure(false);
                if (AstNode* const thenHoistp
                    = extractConditionalDisableSofts(ifp->thensp(), thenCondp)) {
                    hoistListp
                        = hoistListp ? AstNode::addNext(hoistListp, thenHoistp) : thenHoistp;
                }
                VL_DO_DANGLING(thenCondp->deleteTree(), thenCondp);
                if (ifp->elsesp()) {
                    // else branch: accumulated = outer && !this.cond
                    AstNodeExpr* const notInnerp
                        = new AstLogNot{fl, ifp->condp()->cloneTreePure(false)};
                    AstNodeExpr* const elseCondp
                        = outerCondp ? static_cast<AstNodeExpr*>(new AstLogAnd{
                                           fl, outerCondp->cloneTreePure(false), notInnerp})
                                     : notInnerp;
                    if (AstNode* const elseHoistp
                        = extractConditionalDisableSofts(ifp->elsesp(), elseCondp)) {
                        hoistListp
                            = hoistListp ? AstNode::addNext(hoistListp, elseHoistp) : elseHoistp;
                    }
                    VL_DO_DANGLING(elseCondp->deleteTree(), elseCondp);
                }
            } else if (AstConstraintExpr* const exprp = VN_CAST(stmtp, ConstraintExpr)) {
                if (exprp->isDisableSoft() && outerCondp) {
                    FileLine* const fl = exprp->fileline();
                    AstIf* const hoistIfp = new AstIf{fl, outerCondp->cloneTreePure(false),
                                                      buildDisableSoftCallStmt(exprp), nullptr};
                    hoistListp = hoistListp ? AstNode::addNext(hoistListp,
                                                               static_cast<AstNode*>(hoistIfp))
                                            : static_cast<AstNode*>(hoistIfp);
                    // Replace in-tree disable-soft with a no-op boolean
                    // constraint so editSingle() folds cleanly.
                    AstConstraintExpr* const truep
                        = new AstConstraintExpr{fl, new AstConst{fl, AstConst::BitTrue{}}};
                    exprp->replaceWith(truep);
                    VL_DO_DANGLING(exprp->deleteTree(), exprp);
                }
            }
            // foreach/unique bodies are left untouched: disable-soft inside
            // a foreach would need per-iteration condition support, and
            // unique cannot legally contain disable-soft.
        }
        return hoistListp;
    }

public:
    // CONSTRUCTORS
    explicit ConstraintExprVisitor(AstClass* classp, VMemberMap& memberMap, AstNode* nodep,
                                   AstNodeFTask* inlineInitTaskp, AstVar* genp,
                                   AstVar* randModeVarp, std::set<std::string>& writtenVars,
                                   AstNodeFTask* memberselInitTaskp = nullptr,
                                   std::set<AstVar*>* sizeConstrainedArraysp = nullptr)
        : m_classp{classp}
        , m_inlineInitTaskp{inlineInitTaskp}
        , m_memberselInitTaskp{memberselInitTaskp}
        , m_genp{genp}
        , m_randModeVarp{randModeVarp}
        , m_memberMap{memberMap}
        , m_writtenVars{writtenVars}
        , m_sizeConstrainedArraysp{sizeConstrainedArraysp} {
        // Pre-pass before SMT lowering: extract conditional disable-soft
        // directives as runtime AstIf statements and append them to the
        // constraint-items chain so they reach the setup task body.  The SMT
        // visitor skips these via visit(AstIf) above.
        if (AstNode* const hoistListp
            = nodep ? extractConditionalDisableSofts(nodep, nullptr) : nullptr) {
            nodep->addNext(hoistListp);
        }
        iterateAndNextNull(nodep);
    }
};

enum class CaptureMode : uint8_t {
    CAP_NO = 0x0,
    CAP_VALUE = 0x01,
    CAP_THIS = 0x02,
    CAP_F_SET_CLASSORPACKAGEP = 0x4,
    CAP_F_XREF = 0x8
};
CaptureMode operator|(CaptureMode a, CaptureMode b) {
    return static_cast<CaptureMode>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}
CaptureMode operator&(CaptureMode a, CaptureMode b) {
    return static_cast<CaptureMode>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
}
CaptureMode mode(CaptureMode a) { return a & static_cast<CaptureMode>(0x3); }
bool hasFlags(CaptureMode a, CaptureMode flags) {
    return ((static_cast<uint8_t>(a) & 0xc & static_cast<uint8_t>(flags))
            == static_cast<uint8_t>(flags));
}

class CaptureVisitor final : public VNVisitor {
    AstArg* m_argsp = nullptr;  // Original references turned into arguments
    AstNodeModule* m_callerp;  // Module of the outer context (for capturing `this`)
    AstClass* m_targetp;  // Module of inner context (for symbol lookup)
    std::map<const AstVar*, AstVar*> m_varCloneMap;  // Map original var nodes to their clones
    std::set<AstNode*> m_ignore;  // Nodes to ignore for capturing
    AstVar* m_thisp = nullptr;  // Variable for outer context's object, if necessary
    bool m_staticContext = false;  // True when capturing from a static function context
    bool m_receiverIsTarget = false;  // Captured 'this' is the randomized object

    // METHODS

    bool captureVariable(FileLine* const fileline, AstNodeVarRef* varrefp, AstVar*& varp) {
        auto it = m_varCloneMap.find(varrefp->varp());
        if (it == m_varCloneMap.end()) {
            AstVar* const newVarp = varrefp->varp()->cloneTree(false);
            newVarp->fileline(fileline);
            newVarp->varType(VVarType::BLOCKTEMP);
            newVarp->funcLocal(true);
            newVarp->direction(VDirection::INPUT);
            newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            m_varCloneMap.emplace(varrefp->varp(), newVarp);
            varp = newVarp;
            return true;
        }
        varp = it->second;
        return false;
    }

    template <typename T_Node>
    void fixupClassOrPackage(AstNode* memberp, T_Node refp) {
        AstNodeModule* const declClassp = VN_AS(memberp->user2p(), NodeModule);
        if (declClassp != m_targetp) refp->classOrPackagep(declClassp);
    }

    template <typename T_Node>
    bool isReferenceToInnerMember(T_Node nodep) {
        return VN_IS(nodep->fromp(), LambdaArgRef);
    }

    AstVar* importThisp(FileLine* fl) {
        if (!m_thisp) {
            AstClassRefDType* const refDTypep
                = new AstClassRefDType{fl, VN_AS(m_callerp, Class), nullptr};
            v3Global.rootp()->typeTablep()->addTypesp(refDTypep);
            m_thisp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vthis", refDTypep};
            m_thisp->funcLocal(true);
            m_thisp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            m_thisp->direction(VDirection::INPUT);
            m_argsp = AstNode::addNext(m_argsp, new AstArg{fl, "", new AstThisRef{fl, refDTypep}});
        }
        return m_thisp;
    }

    AstVar* getVar(AstVar* const varp) const {
        const auto it = m_varCloneMap.find(varp);
        if (it == m_varCloneMap.end()) return nullptr;
        if (it->second->isStdRandomizeArg()) return nullptr;
        return it->second;
    }

    CaptureMode getVarRefCaptureMode(AstNodeVarRef* varRefp) {
        AstNodeModule* const varModp = VN_AS(varRefp->varp()->user2p(), NodeModule);
        AstClass* const varClassp = VN_CAST(varModp, Class);
        AstClass* const callerClassp = VN_CAST(m_callerp, Class);

        const bool callerIsClass = callerClassp;
        const bool refIsXref = VN_IS(varRefp, VarXRef);
        const bool varIsFuncLocal = varRefp->varp()->isFuncLocal();
        const bool varHasAutomaticLifetime = varRefp->varp()->lifetime().isAutomatic();
        const bool varIsFieldOfCaller = AstClass::isClassExtendedFrom(callerClassp, varClassp);
        const bool varIsParam = varRefp->varp()->isParam();
        const bool varIsConstraintIterator
            = VN_IS(varRefp->varp()->firstAbovep(), ForeachHeader)
              && VN_IS(varRefp->varp()->firstAbovep()->firstAbovep(), ConstraintForeach);
        if (refIsXref) return CaptureMode::CAP_VALUE | CaptureMode::CAP_F_XREF;
        if (varIsConstraintIterator) return CaptureMode::CAP_NO;
        if (varIsFuncLocal && varHasAutomaticLifetime) return CaptureMode::CAP_VALUE;
        if (varIsParam) return CaptureMode::CAP_VALUE;
        // Static var in function (will not be inlined, because it's in class)
        if (callerIsClass && varIsFuncLocal) return CaptureMode::CAP_VALUE;
        // Static class members in static context don't need 'this' capture;
        // V3Class will move both the function and the member to __Vclpkg
        if (m_staticContext && callerIsClass && varIsFieldOfCaller
            && varRefp->varp()->lifetime().isStatic())
            return CaptureMode::CAP_NO;
        // Static fields owned by the randomized type name the same storage through every
        // handle. Preserve their qualified references instead of randomizing an input copy.
        if (!varIsFuncLocal && m_targetp && varClassp && varRefp->varp()->lifetime().isStatic()
            && AstClass::isClassExtendedFrom(m_targetp, varClassp)) {
            return CaptureMode::CAP_NO;
        }
        if (callerIsClass && varIsFieldOfCaller) return CaptureMode::CAP_THIS;
        // Static member of a different class: V3Width replaces AstMemberSel with a bare
        // AstVarRef (classOrPackagep set). Capture current value as a function argument.
        if (callerIsClass && varClassp && !varIsFieldOfCaller
            && varRefp->varp()->lifetime().isStatic())
            return CaptureMode::CAP_VALUE;
        UASSERT_OBJ(!callerIsClass, varRefp, "Invalid reference?");
        return CaptureMode::CAP_VALUE;
    }

    void captureRefByValue(AstNodeVarRef* nodep, CaptureMode capModeFlags) {
        AstVar* newVarp;
        const bool newCapture = captureVariable(nodep->fileline(), nodep, newVarp /*ref*/);
        AstNodeVarRef* const newVarRefp = newCapture ? nodep->cloneTree(false) : nullptr;
        if (!hasFlags(capModeFlags, CaptureMode::CAP_F_SET_CLASSORPACKAGEP)) {
            // Keeping classOrPackagep will cause a broken link after inlining
            nodep->classOrPackagep(nullptr);  // AstScope will figure this out
        }
        nodep->varp(newVarp);
        if (!newCapture) return;
        if (hasFlags(capModeFlags, CaptureMode::CAP_F_XREF)) {
            AstVarRef* const notXVarRefp
                = new AstVarRef{nodep->fileline(), newVarp, VAccess::READ};
            notXVarRefp->classOrPackagep(nodep->classOrPackagep());
            nodep->replaceWith(notXVarRefp);
            nodep->deleteTree();
            nodep = notXVarRefp;
        }
        m_ignore.emplace(nodep);
        m_argsp = AstNode::addNext(m_argsp, new AstArg{nodep->fileline(), "", newVarRefp});
    }

    void captureRefByThis(AstNodeVarRef* nodep, CaptureMode /*capModeFlags*/) {
        AstVar* const thisp = importThisp(nodep->fileline());
        AstVarRef* const thisRefp = new AstVarRef{nodep->fileline(), thisp, nodep->access()};
        thisRefp->user1(true);
        m_ignore.emplace(thisRefp);
        AstMemberSel* const memberSelp
            = new AstMemberSel{nodep->fileline(), thisRefp, nodep->varp()};
        // Preserve random-dependence through this replacement.  Numeric operators
        // use the mark before visiting their operands, so dropping it here would
        // freeze a rand field at its pre-randomize value (notably in shift counts).
        // A field of a different receiver remains an outer, read-only value.
        if (nodep->user1() && (!m_targetp || m_receiverIsTarget)) memberSelp->user1(true);
        // An inherited member belongs to its declaring base class.  When randomizing
        // 'this', retain that owner so the constraint visitor recognizes the field
        // as a solver variable.  For a different receiver, it is an outer value.
        memberSelp->user2p(m_receiverIsTarget ? VN_AS(nodep->varp()->user2p(), NodeModule)
                                              : m_targetp);
        nodep->replaceWith(memberSelp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        m_ignore.emplace(memberSelp);
    }

    // VISITORS

    void visit(AstNodeVarRef* nodep) override {
        if (m_ignore.count(nodep)) return;
        m_ignore.emplace(nodep);
        UASSERT_OBJ(nodep->varp(), nodep, "Variable unlinked");
        if (nodep->varp()->isStdRandomizeArg()) return;
        const CaptureMode capMode = getVarRefCaptureMode(nodep);
        if (mode(capMode) == CaptureMode::CAP_NO) return;
        if (mode(capMode) == CaptureMode::CAP_VALUE) captureRefByValue(nodep, capMode);
        if (mode(capMode) == CaptureMode::CAP_THIS) captureRefByThis(nodep, capMode);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        if (m_ignore.count(nodep)) {
            iterateChildren(nodep);
            return;
        }
        m_ignore.emplace(nodep);
        UASSERT_OBJ(nodep->taskp(), nodep, "Task unlinked");
        // We assume that constraint targets are not referenced this way.
        if (VN_IS(nodep, MethodCall) || VN_IS(nodep, New)) {
            m_ignore.emplace(nodep);
            iterateChildren(nodep);
            return;
        }
        AstClass* classp = VN_CAST(nodep->taskp()->user2p(), Class);
        if ((classp == m_callerp) && VN_IS(m_callerp, Class)) {
            AstArg* const argsp = nodep->argsp();
            if (argsp) argsp->unlinkFrBack();  // TODO: should this be unlinkFrBackWithNext?
            AstVar* const thisp = importThisp(nodep->fileline());
            AstVarRef* const thisRefp = new AstVarRef{
                nodep->fileline(), thisp, nodep->isPure() ? VAccess::READ : VAccess::READWRITE};
            m_ignore.emplace(thisRefp);
            AstMethodCall* const methodCallp
                = new AstMethodCall{nodep->fileline(), thisRefp, thisp->name(), argsp};
            methodCallp->taskp(nodep->taskp());
            methodCallp->dtypep(nodep->dtypep());
            nodep->replaceWith(methodCallp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            m_ignore.emplace(methodCallp);
        }
    }
    void visit(AstMemberSel* nodep) override {
        if (!isReferenceToInnerMember(nodep)) {
            iterateChildren(nodep);
            return;
        }
        AstVarRef* const varRefp
            = new AstVarRef{nodep->fileline(), nodep->varp(), nodep->access()};
        fixupClassOrPackage(nodep->varp(), varRefp);
        varRefp->user1(nodep->user1());
        nodep->replaceWith(varRefp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        m_ignore.emplace(varRefp);
    }
    void visit(AstMethodCall* nodep) override {
        if (!isReferenceToInnerMember(nodep) || m_ignore.count(nodep)) {
            iterateChildren(nodep);
            return;
        }
        AstArg* const argsp = nodep->argsp();
        if (argsp) argsp->unlinkFrBackWithNext();
        AstNodeFTaskRef* taskRefp = nullptr;
        if (AstTask* const taskp = VN_CAST(nodep->taskp(), Task)) {
            taskRefp = new AstTaskRef{nodep->fileline(), taskp, argsp};
        } else if (AstFunc* const taskp = VN_CAST(nodep->taskp(), Func)) {
            taskRefp = new AstFuncRef{nodep->fileline(), taskp, argsp};
        } else {
            nodep->v3fatalSrc("Node needs to point to regular method");
        }
        fixupClassOrPackage(nodep->taskp(), taskRefp);
        taskRefp->user1(nodep->user1());
        nodep->replaceWith(taskRefp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        m_ignore.emplace(taskRefp);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit CaptureVisitor(AstNode* const nodep, AstNodeModule* callerp, AstClass* const targetp,
                            bool staticContext = false, bool receiverIsTarget = false)
        : m_callerp{callerp}
        , m_targetp{targetp}
        , m_staticContext{staticContext}
        , m_receiverIsTarget{receiverIsTarget} {
        iterateAndNextNull(nodep);
    }

    // PUBLIC METHODS

    AstArg* getArgs() const { return m_argsp; }
    AstVar* getThisp() const { return m_thisp; }

    void addFunctionArguments(AstNodeFTask* funcp) const {
        for (AstArg* argp = getArgs(); argp; argp = VN_AS(argp->nextp(), Arg)) {
            if (AstNodeVarRef* varrefp = VN_CAST(argp->exprp(), NodeVarRef)) {
                if ((varrefp->classOrPackagep() == m_callerp) || VN_IS(varrefp, VarXRef)) {
                    // Keeping classOrPackagep will cause a broken link after inlining
                    varrefp->classOrPackagep(nullptr);
                }
                funcp->addStmtsp(getVar(varrefp->varp()));
            } else {
                UASSERT_OBJ(VN_IS(argp->exprp(), ThisRef), argp->exprp(), "Wrong arg expression");
                funcp->addStmtsp(m_thisp);
            }
        }
    }
};

//######################################################################
// Bind a consumer-owned inline randomizer to an explicit receiver. Checkpoint generation
// runs first so its implicit accesses are rebound along with solver setup and callbacks.

class RandomizeReceiverVisitor final : public VNVisitor {
    const AstClass* const m_classp;
    AstVar* const m_receiverp;
    std::set<const AstVar*> m_members;
    std::set<const AstNodeFTask*> m_methods;
    std::set<AstNodeFTaskRef*>& m_nestedCalls;

    AstVarRef* receiverRefp(FileLine* const fl) const {
        return new AstVarRef{fl, m_receiverp, VAccess::READ};
    }
    void visit(AstNodeVarRef* nodep) override {
        if (!m_members.count(nodep->varp())) return;
        AstMemberSel* const selp
            = new AstMemberSel{nodep->fileline(), receiverRefp(nodep->fileline()), nodep->varp()};
        selp->access(nodep->access());
        selp->dtypeFrom(nodep);
        nodep->replaceWith(selp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstThisRef* nodep) override {
        const AstClassRefDType* const dtypep = VN_AS(nodep->dtypep()->skipRefp(), ClassRefDType);
        if (!AstClass::isClassExtendedFrom(m_classp, dtypep->classp())) return;
        nodep->replaceWith(receiverRefp(nodep->fileline()));
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        iterateChildren(nodep);
        if (VN_IS(nodep, MethodCall) || VN_IS(nodep, New) || !m_methods.count(nodep->taskp())) {
            return;
        }
        AstArg* const argsp = nodep->argsp() ? nodep->argsp()->unlinkFrBackWithNext() : nullptr;
        AstMethodCall* const callp = new AstMethodCall{
            nodep->fileline(), receiverRefp(nodep->fileline()), nodep->taskp()->name(), argsp};
        callp->taskp(nodep->taskp());
        callp->dtypeFrom(nodep);
        if (m_nestedCalls.erase(nodep)) m_nestedCalls.emplace(callp);
        nodep->replaceWith(callp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    RandomizeReceiverVisitor(AstClass* const classp, AstFunc* const funcp, AstVar* const receiverp,
                             std::set<AstNodeFTaskRef*>& nestedCalls)
        : m_classp{classp}
        , m_receiverp{receiverp}
        , m_nestedCalls{nestedCalls} {
        classp->foreachMember([&](AstClass* const, AstVar* const varp) {
            if (!varp->isFuncLocal() && !varp->isParam() && !varp->lifetime().isStatic()) {
                m_members.emplace(varp);
            }
        });
        classp->foreachMember(
            [&](AstClass* const, AstNodeFTask* const taskp) { m_methods.emplace(taskp); });
        iterate(funcp);
    }
};

//######################################################################
// Visitor that defines a randomize method where needed

class RandomizeVisitor final : public VNVisitor {
    // NODE STATE
    // Cleared on Netlist
    //  AstClass::user1()       -> bool.  Set true to indicate needs randomize processing
    //  AstVar::user2p()        -> AstNodeModule*. Pointer to containing module
    //  AstNodeFTask::user2p()  -> AstNodeModule*. Pointer to containing module
    //  AstEnumDType::user2()   -> AstVar*.  Pointer to table with enum values
    //  AstConstraint::user2p() -> AstTask*. Pointer to constraint setup procedure
    //  AstClass::user2p()      -> AstVar*.  Rand mode state variable
    //  AstVar::user3()         -> bool. Handled in constraints
    //  AstClass::user3p()      -> AstVar*.  Constrained randomizer variable
    //  AstConstraint::user3p() -> AstTask*. Pointer to resize procedure
    //  AstConstraintForeach::user3p() -> AstNode*. Dist bucket preamble stmts (foreach case)
    //  AstClass::user4p()      -> AstVar*.  Constraint mode state variable
    //  AstVar::user4p()        -> AstVar*.  Size variable for constrained queues
    //  AstNodeFTaskRef::user4() -> bool.  Processed
    //  AstMemberSel::user2p()  -> AstNodeModule*. Pointer to containing module
    // VNUser1InUse    m_inuser1;      (Allocated for use in RandomizeMarkVisitor)
    // VNUser2InUse    m_inuser2;      (Allocated for use in RandomizeMarkVisitor)
    const VNUser3InUse m_inuser3;
    const VNUser4InUse m_inuser4;

    // STATE
    V3UniqueNames m_inlineUniqueNames;  // For generating unique function names
    V3UniqueNames m_libraryInlineUniqueNames{"__Vrandwith"};  // Module-local inline helpers
    V3UniqueNames m_receiverUniqueNames{"__VrandTarget"};  // Module-local receiver captures
    V3UniqueNames m_modeUniqueNames{"__Vmode"};  // For generating unique rand/constraint
                                                 // mode state var names
    V3UniqueNames m_libraryModeUniqueNames{"__Vmode"};  // Module-local mode names in libraries
    V3UniqueNames m_inlineUniqueStdName{"__VStdrand"};
    VMemberMap m_memberMap;  // Member names cached for fast lookup
    AstNodeModule* m_modp = nullptr;  // Current module
    std::set<const AstClass*> m_processedClasses;  // Classes prepared in inheritance order
    std::set<const AstClass*> m_stablePrePostClasses;  // Canonical library callback slots
    std::unordered_map<AstNodeModule*, AstVar*> m_stdMap;  // Map from module/class to AST Var
    const AstNodeFTask* m_ftaskp = nullptr;  // Current function/task
    AstNodeStmt* m_stmtp = nullptr;  // Current statement
    AstDynArrayDType* m_dynarrayDtp = nullptr;  // Dynamic array type (for rand mode)
    size_t m_enumValueTabCount = 0;  // Number of tables with enum values created
    int m_randCaseNum = 0;  // Randcase number within a module for var naming
    int m_distNum = 0;  // Dist bucket variable counter within a module for var naming
    std::map<std::string, AstCDType*> m_randcDtypes;  // RandC data type deduplication
    AstConstraint* m_constraintp = nullptr;  // Current constraint
    std::set<std::string> m_writtenVars;  // Track write_var calls per class to avoid duplicates
    std::map<AstClass*, std::set<AstVar*>> m_sizeConstrainedArrays;  // Per-class arrays
    std::map<AstConstraint*, std::set<AstVar*>>
        m_constraintSizeArrays;  // Includes inherited tasks
    std::set<const AstConstraint*> m_globalConstraints;  // Ownership survives AST lowering
    std::map<AstClass*, AstVar*>
        m_staticConstraintModeVars;  // Static constraint mode vars per class
    std::map<AstClass*, AstVar*> m_staticRandModeVars;  // Static rand mode vars per class
    std::set<std::pair<AstNodeFTask*, AstVar*>>
        m_ctorRandModeBindings;  // Already wired generator/mode pairs
    std::set<std::pair<AstNodeFTask*, AstVar*>>
        m_ctorStaticRandModeBindings;  // Already wired static generator/mode pairs
    std::map<AstClass*, std::pair<bool, bool>>
        m_prePostWrap;  // Per-handle-type pre/post virtual wrapper presence
    struct CheckpointFunction final {
        AstClass* classp;
        AstFunc* funcp;
        AstNode* afterPrep;
        AstNode* beforePostp;
        AstVar* resultp;
    };
    std::vector<CheckpointFunction> m_checkpointFunctions;
    struct ConsumerFunction final {
        AstClass* classp;
        AstFunc* funcp;
        AstVar* receiverp;
    };
    std::vector<ConsumerFunction> m_consumerFunctions;
    std::map<AstClass*, AstTask*> m_checkpointTasks;
    std::set<AstVar*> m_randcStateVars;
    AstCDType* m_checkpointDtypep = nullptr;
    std::map<AstNodeFTask*, AstVar*> m_nestedRandomizeArgs;
    std::set<AstNodeFTaskRef*> m_nestedRandomizeCalls;
    std::set<const AstTask*> m_populatedNestedCallbacks;  // Callback bodies generated once
    std::map<AstClass*, bool> m_hierarchyRandClassMembers;
    V3UniqueNames m_randArrayUniqueNames{"__Vrandarr"};
    V3UniqueNames m_foreachHelperNames{"__VforeachRandom"};

    // METHODS
    // Check if two nodes are semantically equivalent (not pointer equality):
    static bool isSimilarNode(const AstNodeExpr* withExpr, const AstNodeExpr* argExpr) {
        // VarRef: compare variable pointers
        if (VN_IS(argExpr, VarRef) && VN_IS(withExpr, VarRef)) {
            return VN_AS(withExpr, VarRef)->varp() == VN_AS(argExpr, VarRef)->varp();
        }
        // MemberSel: compare object and member (obj.y)
        if (VN_IS(argExpr, MemberSel) && VN_IS(withExpr, MemberSel)) {
            const AstMemberSel* const withMSp = VN_AS(withExpr, MemberSel);
            const AstMemberSel* const argMSp = VN_AS(argExpr, MemberSel);
            if (withMSp->varp() != argMSp->varp()) return false;
            // Recursively compare the base object expression
            return isSimilarNode(withMSp->fromp(), argMSp->fromp());
        }
        // ArraySel: compare array base and index (arr[i])
        if (VN_IS(argExpr, ArraySel) && VN_IS(withExpr, ArraySel)) {
            const AstArraySel* const withASp = VN_AS(withExpr, ArraySel);
            const AstArraySel* const argASp = VN_AS(argExpr, ArraySel);
            // Before checking Sel type index, check if both are Const
            if (VN_IS(withASp->bitp(), Const) && VN_IS(argASp->bitp(), Const)) {
                const AstConst* const withIdxp = VN_AS(withASp->bitp(), Const);
                const AstConst* const argIdxp = VN_AS(argASp->bitp(), Const);
                return isSimilarNode(withASp->fromp(), argASp->fromp())
                       && withIdxp->num().isCaseEq(argIdxp->num());
            }
            // Index must be Sel type, extract VarRef using fromp()
            if (!VN_IS(withASp->bitp(), Sel) || !VN_IS(argASp->bitp(), Sel)) return false;
            const AstNodeExpr* const withIdxp = VN_AS(withASp->bitp(), Sel)->fromp();
            const AstNodeExpr* const argIdxp = VN_AS(argASp->bitp(), Sel)->fromp();
            return isSimilarNode(withASp->fromp(), argASp->fromp())
                   && isSimilarNode(withIdxp, argIdxp);
        }
        return false;
    }
    // Expand unique{a,b,c} with explicit elements into pairwise != constraints.
    // Whole-array unique{arr} is left for ConstraintExprVisitor's rand_unique handling.
    // Recurses into conditional and foreach bodies, so that the pairwise
    // constraints stay under the guard they were written under.
    static void expandUniqueElementList(AstNode* itemsp) {
        AstNode* itemp = itemsp;
        while (itemp) {
            AstNode* const nextp = itemp->nextp();
            if (const AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf)) {
                expandUniqueElementList(ifp->thensp());
                expandUniqueElementList(ifp->elsesp());
                itemp = nextp;
                continue;
            }
            if (const AstConstraintForeach* const foreachp = VN_CAST(itemp, ConstraintForeach)) {
                expandUniqueElementList(foreachp->bodyp());
                itemp = nextp;
                continue;
            }
            AstConstraintUnique* const uniquep = VN_CAST(itemp, ConstraintUnique);
            if (!uniquep) {
                itemp = nextp;
                continue;
            }

            std::vector<AstNodeExpr*> exprItems;
            bool hasArrayVarRef = false;
            for (AstNode* rp = uniquep->rangesp(); rp; rp = rp->nextp()) {
                if (const AstVarRef* const vrp = VN_CAST(rp, VarRef)) {
                    // A container's elements are made distinct by rand_unique, not pairwise
                    const AstNodeDType* const dtypep = vrp->varp()->dtypep()->skipRefp();
                    if (VN_IS(dtypep, NodeArrayDType) || VN_IS(dtypep, QueueDType)
                        || VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, AssocArrayDType)
                        || VN_IS(dtypep, WildcardArrayDType)) {
                        hasArrayVarRef = true;
                        continue;
                    }
                }
                exprItems.push_back(VN_AS(rp, NodeExpr));
            }

            if (exprItems.size() >= 2) {
                FileLine* const fl = uniquep->fileline();
                for (size_t i = 0; i < exprItems.size(); i++) {
                    for (size_t j = i + 1; j < exprItems.size(); j++) {
                        AstNodeExpr* const lhsp = exprItems[i]->cloneTree(false);
                        AstNodeExpr* const rhsp = exprItems[j]->cloneTree(false);
                        AstNeq* const neqp = new AstNeq{fl, lhsp, rhsp};
                        neqp->user1(true);
                        AstConstraintExpr* const cexprp = new AstConstraintExpr{fl, neqp};
                        uniquep->addNextHere(cexprp);
                    }
                }
                if (!hasArrayVarRef) {
                    uniquep->unlinkFrBack();
                    VL_DO_DANGLING(uniquep->deleteTree(), uniquep);
                }
            } else if (exprItems.size() == 1 && !hasArrayVarRef) {
                // A set of one element is unique whatever that element holds
                uniquep->unlinkFrBack();
                VL_DO_DANGLING(uniquep->deleteTree(), uniquep);
            }
            itemp = nextp;
        }
    }
    void createRandomGenerator(AstClass* const classp) {
        if (classp->user3p()) return;
        if (classp->extendsp()) {
            createRandomGenerator(classp->extendsp()->classp());
            return;
        }
        AstVar* const genp = new AstVar{classp->fileline(), VVarType::MEMBER, "constraint",
                                        classp->findBasicDType(VBasicDTypeKwd::RANDOM_GENERATOR)};
        genp->user2p(classp);
        classp->addMembersp(genp);
        classp->user3p(genp);
    }
    AstVar* createStdRandomGenerator(AstNodeModule* const modp) {
        auto it = m_stdMap.find(modp);
        if (it == m_stdMap.end()) {
            AstVar* const stdgenp = new AstVar{
                modp->fileline(), VN_IS(modp, Class) ? VVarType::MEMBER : VVarType::VAR, "stdrand",
                modp->findBasicDType(VBasicDTypeKwd::RANDOM_STDGENERATOR)};
            stdgenp->fileline()->warnOff(V3ErrorCode::IMPURE, true);
            modp->addStmtsp(stdgenp);
            m_stdMap.emplace(modp, stdgenp);
            return stdgenp;
        }
        return it->second;
    }
    AstVar* getRandomGenerator(AstClass* const classp) {
        if (classp->user3p()) return VN_AS(classp->user3p(), Var);
        if (classp->extendsp()) return getRandomGenerator(classp->extendsp()->classp());
        return nullptr;
    }
    AstTask* getCreateConstraintSetupFunc(AstClass* classp) {
        static const char* const name = "__Vsetup_constraints";
        AstTask* setupAllTaskp = VN_AS(m_memberMap.findMember(classp, name), Task);
        if (setupAllTaskp) return setupAllTaskp;
        setupAllTaskp = new AstTask{classp->fileline(), "__Vsetup_constraints", nullptr};
        setupAllTaskp->classMethod(true);
        setupAllTaskp->isVirtual(true);
        classp->addMembersp(setupAllTaskp);
        m_memberMap.insert(classp, setupAllTaskp);
        return setupAllTaskp;
    }
    AstTask* getCreateAggrResizeTask(AstClass* const classp) {
        static const char* const name = "__Vresize_constrained_arrays";
        AstTask* resizeTaskp = VN_AS(m_memberMap.findMember(classp, name), Task);
        if (resizeTaskp) return resizeTaskp;
        resizeTaskp = new AstTask{classp->fileline(), name, nullptr};
        resizeTaskp->classMethod(true);
        resizeTaskp->isVirtual(true);
        classp->addMembersp(resizeTaskp);
        m_memberMap.insert(classp, resizeTaskp);
        return resizeTaskp;
    }
    AstVar* getCreateRandModeVar(AstClass* const classp) {
        if (classp->user2p()) return VN_AS(classp->user2p(), Var);
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getCreateRandModeVar(extendsp->classp());
        }
        AstVar* const randModeVarp = createModeVar(classp, "__Vrandmode");
        classp->user2p(randModeVarp);
        return randModeVarp;
    }
    AstVar* getCreateConstraintModeVar(AstClass* const classp) {
        if (classp->user4p()) return VN_AS(classp->user4p(), Var);
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getCreateConstraintModeVar(extendsp->classp());
        }
        AstVar* const constraintModeVarp = createModeVar(classp, "__Vconstraintmode");
        classp->user4p(constraintModeVarp);
        return constraintModeVarp;
    }
    static AstVar* getConstraintModeVar(AstClass* const classp) {
        if (classp->user4p()) return VN_AS(classp->user4p(), Var);
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getConstraintModeVar(extendsp->classp());
        }
        return nullptr;
    }
    AstVar* getCreateStaticConstraintModeVar(AstClass* const classp) {
        auto it = m_staticConstraintModeVars.find(classp);
        if (it != m_staticConstraintModeVars.end()) return it->second;
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getCreateStaticConstraintModeVar(extendsp->classp());
        }
        AstVar* const staticModeVarp = createStaticModeVar(classp, "__Vstaticconstraintmode");
        m_staticConstraintModeVars[classp] = staticModeVarp;
        return staticModeVarp;
    }
    AstVar* getStaticConstraintModeVar(AstClass* const classp) {
        auto it = m_staticConstraintModeVars.find(classp);
        if (it != m_staticConstraintModeVars.end()) return it->second;
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getStaticConstraintModeVar(extendsp->classp());
        }
        return nullptr;
    }
    AstVar* getCreateStaticRandModeVar(AstClass* const classp) {
        if (m_staticRandModeVars.count(classp)) return m_staticRandModeVars[classp];
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getCreateStaticRandModeVar(extendsp->classp());
        }
        AstVar* const staticModeVarp = createStaticModeVar(classp, "__Vstaticrandmode");
        m_staticRandModeVars[classp] = staticModeVarp;
        return staticModeVarp;
    }
    AstVar* getStaticRandModeVar(AstClass* const classp) {
        if (m_staticRandModeVars.count(classp)) return m_staticRandModeVars[classp];
        if (AstClassExtends* const extendsp = classp->extendsp()) {
            return getStaticRandModeVar(extendsp->classp());
        }
        return nullptr;
    }
    AstVar* createModeVar(AstClass* const classp, const char* const name) {
        FileLine* const fl = classp->fileline();
        if (!m_dynarrayDtp) {
            m_dynarrayDtp = new AstDynArrayDType{
                fl, v3Global.rootp()->typeTablep()->findBitDType()->dtypep()};
            m_dynarrayDtp->dtypep(m_dynarrayDtp);
            v3Global.rootp()->typeTablep()->addTypesp(m_dynarrayDtp);
        }
        // MEMBER, not MODULETEMP, so V3Localize does not localize it into new().
        AstVar* const modeVarp = new AstVar{fl, VVarType::MEMBER, name, m_dynarrayDtp};
        modeVarp->user2p(classp);
        classp->addStmtsp(modeVarp);
        return modeVarp;
    }
    AstVar* createStaticModeVar(AstClass* const classp, const char* const name) {
        // Create a static variable that will be shared across all instances.
        // By setting lifetime to STATIC_EXPLICIT, V3Class will move this to the class package.
        FileLine* const fl = classp->fileline();
        if (!m_dynarrayDtp) {
            m_dynarrayDtp = new AstDynArrayDType{
                fl, v3Global.rootp()->typeTablep()->findBitDType()->dtypep()};
            m_dynarrayDtp->dtypep(m_dynarrayDtp);
            v3Global.rootp()->typeTablep()->addTypesp(m_dynarrayDtp);
        }
        AstVar* const modeVarp = new AstVar{fl, VVarType::MODULETEMP, name, m_dynarrayDtp};
        modeVarp->lifetime(VLifetime::STATIC_EXPLICIT);
        // Note: user2p is set to classp here. V3Scope will later update varScopep
        // to point to the package scope when the variable is moved by V3Class.
        modeVarp->user2p(classp);
        classp->addStmtsp(modeVarp);
        // Register so findStaticRandModeVarMember sees it through the already
        // scanned member cache
        m_memberMap.insert(classp, modeVarp);
        return modeVarp;
    }
    static void addSetRandMode(AstNodeFTask* const ftaskp, AstVar* const genp,
                               AstVar* const randModeVarp) {
        FileLine* const fl = ftaskp->fileline();
        AstCMethodHard* const setRandModep = new AstCMethodHard{
            fl, new AstVarRef{fl, VN_AS(genp->user2p(), NodeModule), genp, VAccess::WRITE},
            VCMethod::CLASS_SET_RANDMODE,
            new AstVarRef{fl, VN_AS(randModeVarp->user2p(), NodeModule), randModeVarp,
                          VAccess::READ}};
        setRandModep->dtypeSetVoid();
        ftaskp->addStmtsp(setRandModep->makeStmt());
    }
    static void addSetStaticRandMode(AstNodeFTask* const ftaskp, AstVar* const genp,
                                     AstVar* const staticRandModeVarp) {
        FileLine* const fl = ftaskp->fileline();
        AstCMethodHard* const setp = new AstCMethodHard{
            fl, new AstVarRef{fl, VN_AS(genp->user2p(), NodeModule), genp, VAccess::WRITE},
            VCMethod::RANDOMIZER_SET_STATIC_RANDMODE,
            new AstVarRef{fl, VN_AS(staticRandModeVarp->user2p(), NodeModule), staticRandModeVarp,
                          VAccess::READ}};
        setp->dtypeSetVoid();
        ftaskp->addStmtsp(setp->makeStmt());
    }
    void createRandomizeClassVars(AstNetlist* const netlistp) {
        // Defer init to one emission per root with max descendant count;
        // super.new() runs Base ctor before Derived can resize the static array.
        std::map<AstClass*, uint32_t> rootStaticRandModeCount;
        netlistp->foreach([this, &rootStaticRandModeCount](AstClass* const classp) {
            bool hasConstraints = false;
            uint32_t randModeCount = 0;
            uint32_t staticRandModeCount = 0;
            uint32_t constraintModeCount = 0;
            uint32_t staticConstraintModeCount = 0;
            classp->foreachMember([&](AstClass*, AstNode* memberp) {
                // SystemVerilog only allows single inheritance, so we don't need to worry about
                // index overlap. If the index > 0, it's already been set.
                if (AstConstraint* const constrp = VN_CAST(memberp, Constraint)) {
                    hasConstraints = true;
                    RandomizeMode constraintMode = {.asInt = memberp->user1()};
                    if (!constraintMode.usesMode) return;
                    if (constraintMode.index == 0) {
                        // Use separate index counters for static vs non-static constraints
                        if (constrp->isStatic()) {
                            constraintMode.index = staticConstraintModeCount++;
                        } else {
                            constraintMode.index = constraintModeCount++;
                        }
                        memberp->user1(constraintMode.asInt);
                    } else {
                        if (constrp->isStatic()) {
                            staticConstraintModeCount = constraintMode.index + 1;
                        } else {
                            constraintModeCount = constraintMode.index + 1;
                        }
                    }
                } else if (AstVar* const varp = VN_CAST(memberp, Var)) {
                    RandomizeMode randMode = {.asInt = memberp->user1()};
                    if (!randMode.usesMode) return;
                    const bool isStaticVar = varp->lifetime().isStatic();
                    const uint32_t slots = randModeSlots(varp);
                    if (randMode.index == 0) {
                        if (isStaticVar) {
                            randMode.index = staticRandModeCount;
                            staticRandModeCount += slots;
                        } else {
                            randMode.index = randModeCount;
                            randModeCount += slots;
                        }
                        memberp->user1(randMode.asInt);
                    } else {
                        if (isStaticVar) {
                            staticRandModeCount = randMode.index + slots;
                        } else {
                            randModeCount = randMode.index + slots;
                        }
                    }
                }
            });
            // Also account for rand_mode indices from globalConstrained sub-objects.
            // When constraints from sub-objects are flattened into this class's constraint
            // setup functions, the generated code references this->__Vrandmode.at(index).
            // We must ensure this class's __Vrandmode is initialized to cover those indices.
            {
                std::function<void(AstClass*)> findSubObjRandModes = [&](AstClass* subClassp) {
                    subClassp->foreachMember([&](AstClass*, AstNode* subMemberp) {
                        if (AstVar* const subVarp = VN_CAST(subMemberp, Var)) {
                            const RandomizeMode rm = {.asInt = subVarp->user1()};
                            if (!rm.usesMode) return;
                            // Static rand vars index into their own class's static
                            // rand mode array, not into the outer __Vrandmode.
                            if (subVarp->lifetime().isStatic()) return;
                            const uint32_t needed = rm.index + randModeSlots(subVarp);
                            if (needed > randModeCount) randModeCount = needed;
                        }
                    });
                };
                classp->foreachMember([&](AstClass*, AstVar* memberVarp) {
                    if (!memberVarp->globalConstrained()) return;
                    const AstNodeDType* const dtypep = memberVarp->dtypep()->skipRefp();
                    const AstClassRefDType* const classRefp = VN_CAST(dtypep, ClassRefDType);
                    if (!classRefp) return;
                    findSubObjRandModes(classRefp->classp());
                });
            }
            if (hasConstraints) createRandomGenerator(classp);
            if (randModeCount > 0) {
                AstVar* const randModeVarp = getCreateRandModeVar(classp);
                makeModeInit(randModeVarp, classp, randModeCount);
            }
            if (constraintModeCount > 0) {
                AstVar* const constraintModeVarp = getCreateConstraintModeVar(classp);
                makeModeInit(constraintModeVarp, classp, constraintModeCount);
            }
            if (staticConstraintModeCount > 0) {
                AstVar* const staticConstraintModeVarp = getCreateStaticConstraintModeVar(classp);
                makeStaticModeInit(staticConstraintModeVarp, classp, staticConstraintModeCount);
            }
            if (staticRandModeCount > 0) {
                getCreateStaticRandModeVar(classp);
                AstClass* rootp = classp;
                while (AstClassExtends* const ep = rootp->extendsp()) rootp = ep->classp();
                uint32_t& slot = rootStaticRandModeCount[rootp];
                if (staticRandModeCount > slot) slot = staticRandModeCount;
            }
        });
        for (const auto& kv : rootStaticRandModeCount) emitRootStaticModeInit(kv.first, kv.second);
    }
    void emitRootStaticModeInit(AstClass* const rootp, const uint32_t count) {
        AstVar* const staticRandModeVarp = m_staticRandModeVars[rootp];
        UASSERT_OBJ(staticRandModeVarp, rootp, "Root must have a static rand-mode var");
        makeStaticModeInit(staticRandModeVarp, rootp, count);
    }
    void makeModeInit(AstVar* modeVarp, AstClass* classp, uint32_t modeCount) {
        AstNodeModule* const modeVarModp = VN_AS(modeVarp->user2p(), NodeModule);
        FileLine* fl = modeVarp->fileline();
        AstCMethodHard* const dynarrayNewp
            = new AstCMethodHard{fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::WRITE},
                                 VCMethod::DYN_RESIZE, new AstConst{fl, modeCount}};
        dynarrayNewp->dtypeSetVoid();
        AstNodeFTask* const ctorNewp = VN_AS(m_memberMap.findMember(classp, "new"), NodeFTask);
        UASSERT_OBJ(ctorNewp, classp, "No new() in class");
        // Base constructors can change inherited modes. Initialize only the slots
        // added by this constructor, preserving all previously initialized entries.
        AstVar* const oldSizep
            = new AstVar{fl, VVarType::BLOCKTEMP, "__VmodeOldSize", modeVarp->findUInt32DType()};
        oldSizep->funcLocal(true);
        oldSizep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstCMethodHard* const sizep
            = new AstCMethodHard{fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::READ},
                                 VCMethod::DYN_SIZE, nullptr};
        sizep->dtypeSetUInt32();
        AstNode* const initStmtsp = oldSizep;
        initStmtsp->addNext(new AstAssign{fl, new AstVarRef{fl, oldSizep, VAccess::WRITE}, sizep});
        initStmtsp->addNext(dynarrayNewp->makeStmt());
        initStmtsp->addNext(makeModeSetLoop(
            fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::WRITE}, new AstConst{fl, 1},
            true, new AstVarRef{fl, oldSizep, VAccess::READ}));
        AstNode* const initFirstp = new AstBegin{fl, "", initStmtsp, true};
        // Prepend init code before user statements in constructor body, but after
        // var declarations and super.new(). This ensures that user's constraint_mode()
        // or rand_mode() calls in the constructor execute after mode arrays are initialized.
        // Pattern from V3LinkDot::addImplicitSuperNewCall.
        for (AstNode* stmtp = ctorNewp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (!VN_IS(stmtp, NodeStmt)) continue;  // Skip var declarations
            if (const AstStmtExpr* const sep = VN_CAST(stmtp, StmtExpr)) {
                if (VN_IS(sep->exprp(), New)) continue;  // Skip super.new()
            }
            // Found first user statement - insert init code before it
            stmtp->addHereThisAsNext(initFirstp);
            return;
        }
        // No user statements (empty constructor or only var decls/super.new)
        ctorNewp->addStmtsp(initFirstp);
    }
    void makeStaticModeInit(AstVar* modeVarp, AstClass* classp, uint32_t modeCount) {
        // For static constraint mode, we need lazy initialization since it's shared across
        // instances. Generate: if (size() == 0) { resize(N); set all to 1; }
        AstNodeModule* const modeVarModp = VN_AS(modeVarp->user2p(), NodeModule);
        FileLine* fl = modeVarp->fileline();

        // Build the condition: size() == 0
        AstCMethodHard* const sizep
            = new AstCMethodHard{fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::READ},
                                 VCMethod::DYN_SIZE, nullptr};
        sizep->dtypeSetUInt32();
        AstEq* const condp = new AstEq{fl, sizep, new AstConst{fl, 0}};

        // Build the then-block: resize and set all to 1
        AstCMethodHard* const dynarrayNewp
            = new AstCMethodHard{fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::WRITE},
                                 VCMethod::DYN_RESIZE, new AstConst{fl, modeCount}};
        dynarrayNewp->dtypeSetVoid();
        AstNode* const thenStmtsp = dynarrayNewp->makeStmt();
        thenStmtsp->addNext(
            makeModeSetLoop(fl, new AstVarRef{fl, modeVarModp, modeVarp, VAccess::WRITE},
                            new AstConst{fl, 1}, true));

        // Build the if statement
        AstIf* const ifp = new AstIf{fl, condp, thenStmtsp};

        // Add to new() constructor
        AstNodeFTask* const newp = VN_AS(m_memberMap.findMember(classp, "new"), NodeFTask);
        UASSERT_OBJ(newp, classp, "No new() in class");
        newp->addStmtsp(ifp);
    }
    static AstNode* makeModeSetLoop(FileLine* const fl, AstNodeExpr* const lhsp,
                                    AstNodeExpr* const rhsp, bool inTask,
                                    AstNodeExpr* const startp = nullptr,
                                    AstNodeExpr* const endp = nullptr) {
        AstVar* const iterVarp = new AstVar{fl, VVarType::BLOCKTEMP, "i", lhsp->findUInt32DType()};
        iterVarp->funcLocal(inTask);
        iterVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstNodeExpr* sizep = endp;
        if (!sizep) {
            AstCMethodHard* const methodp
                = new AstCMethodHard{fl, lhsp, VCMethod::DYN_SIZE, nullptr};
            methodp->dtypeSetUInt32();
            sizep = methodp;
        }
        AstCMethodHard* const setp
            = new AstCMethodHard{fl, lhsp->cloneTree(false), VCMethod::ARRAY_AT_WRITE,
                                 new AstVarRef{fl, iterVarp, VAccess::READ}};
        setp->dtypeSetUInt32();
        AstNode* const stmtsp = iterVarp;
        stmtsp->addNext(new AstAssign{fl, new AstVarRef{fl, iterVarp, VAccess::WRITE},
                                      startp ? startp : new AstConst{fl, 0}});

        AstLoop* const loopp = new AstLoop{fl};
        stmtsp->addNext(loopp);
        loopp->addStmtsp(new AstLoopTest{
            fl, loopp, new AstLt{fl, new AstVarRef{fl, iterVarp, VAccess::READ}, sizep}});
        loopp->addStmtsp(new AstAssign{fl, setp, rhsp});
        loopp->addStmtsp(new AstAssign{
            fl, new AstVarRef{fl, iterVarp, VAccess::WRITE},
            new AstAdd{fl, new AstConst{fl, 1}, new AstVarRef{fl, iterVarp, VAccess::READ}}});
        return new AstBegin{fl, "", stmtsp, true};
    }
    AstNodeStmt* wrapIfRandMode(AstClass* classp, AstVar* const varp, AstNodeStmt* stmtp,
                                const AstNodeExpr* const accessp = nullptr) {
        const RandomizeMode rmode = {.asInt = varp->user1()};
        AstVar* const modeVarp = varp->lifetime().isStatic() ? getStaticRandModeVar(classp)
                                                             : getRandModeVarFromClass(classp);
        if (rmode.usesMode && accessp && findRandModeArraySel(accessp, varp)) {
            FileLine* const fl = stmtp->fileline();
            AstCMethodHard* const atp = new AstCMethodHard{
                fl,
                new AstVarRef{fl, VN_AS(modeVarp->user2p(), NodeModule), modeVarp, VAccess::READ},
                VCMethod::ARRAY_AT, randModeIndexp(fl, varp, accessp, rmode.index)};
            atp->dtypeSetUInt32();
            return new AstIf{fl, atp, stmtp};
        }
        return VN_AS(wrapIfMode(rmode, modeVarp, stmtp), NodeStmt);
    }
    AstNode* wrapIfConstraintMode(AstClass* classp, AstConstraint* const constrp, AstNode* stmtp) {
        const RandomizeMode rmode = {.asInt = constrp->user1()};
        AstVar* const modeVarp = constrp->isStatic() ? getStaticConstraintModeVar(classp)
                                                     : getConstraintModeVar(classp);
        return wrapIfMode(rmode, modeVarp, stmtp);
    }
    static AstNode* wrapIfMode(const RandomizeMode mode, AstVar* modeVarp, AstNode* stmtp) {
        FileLine* const fl = stmtp->fileline();
        if (mode.usesMode) {
            // user2p can be either AstClass or AstClassPackage (for static constraints)
            AstNodeModule* const modp = VN_AS(modeVarp->user2p(), NodeModule);
            AstCMethodHard* const atp
                = new AstCMethodHard{fl, new AstVarRef{fl, modp, modeVarp, VAccess::READ},
                                     VCMethod::ARRAY_AT, new AstConst{fl, mode.index}};
            atp->dtypeSetUInt32();
            return new AstIf{fl, atp, stmtp};
        }
        return stmtp;
    }
    AstVar* enumValueTabp(AstEnumDType* const nodep) {
        if (nodep->user2p()) return VN_AS(nodep->user2p(), Var);
        UINFO(9, "Construct Venumvaltab " << nodep);
        AstNodeArrayDType* const vardtypep = new AstUnpackArrayDType{
            nodep->fileline(), nodep->dtypep(),
            new AstRange{nodep->fileline(), static_cast<int>(nodep->itemCount()), 0}};
        AstInitArray* const initp = new AstInitArray{nodep->fileline(), vardtypep, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(vardtypep);
        string tableId = cvtToStr(m_enumValueTabCount++);
        if (v3Global.opt.outputGroupsLibrary() > 0) {
            // Global traversal order changes when an unrelated consumer design is added.  Base
            // reusable-library enum value table names on their source definition so library
            // objects have the same ABI in every consuming project.
            string hashInput = nodep->fileline()->filename();
            hashInput += ':' + cvtToStr(nodep->fileline()->firstLineno());
            hashInput += ':' + cvtToStr(nodep->fileline()->firstColumn());
            hashInput += ':' + cvtToStr(nodep->width());
            hashInput += nodep->isSigned() ? ":signed" : ":unsigned";
            for (const AstEnumItem* itemp = nodep->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), EnumItem)) {
                const AstConst* const valuep = VN_AS(itemp->valuep(), Const);
                hashInput += ':' + itemp->name() + '=' + valuep->num().ascii(false);
            }
            tableId = "z" + VHashSha256{hashInput}.digestHex().substr(0, 16);
        }
        AstVar* const varp = new AstVar{nodep->fileline(), VVarType::MODULETEMP,
                                        "__Venumvaltab_" + tableId, vardtypep};
        varp->isConst(true);
        varp->isStatic(true);
        varp->valuep(initp);
        // Add to root, as don't know module we are in, and aids later structure sharing
        v3Global.rootp()->dollarUnitPkgAddp()->addStmtsp(varp);

        UASSERT_OBJ(nodep->itemsp(), nodep, "Enum without items");
        for (AstEnumItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), EnumItem)) {
            AstConst* const vconstp = VN_AS(itemp->valuep(), Const);
            UASSERT_OBJ(vconstp, nodep, "Enum item without constified value");
            initp->addValuep(vconstp->cloneTree(false));
        }
        nodep->user2p(varp);
        return varp;
    }

    AstCDType* findVlRandCDType(FileLine* const fl, uint64_t items) {
        // For 8 items we need to have a 9 item LFSR so items is max count
        // width(items) = log2(items) + 1
        const std::string type = AstCDType::typeToHold(V3Number::log2bQuad(items) + 1);
        const std::string name = "VlRandC<" + type + ", " + cvtToStr(items) + "ULL>";
        // Create or reuse (to avoid duplicates) randomization object dtype
        const auto pair = m_randcDtypes.emplace(name, nullptr);
        if (pair.second) {
            AstCDType* newp = new AstCDType{fl, name};
            v3Global.rootp()->typeTablep()->addTypesp(newp);
            pair.first->second = newp;
        }
        return pair.first->second;
    }

    AstVar* newRandcVarsp(AstVar* const varp, AstClass* const classp) {
        // Might be called multiple times on same var, if var is referenced in class extends,
        // If so, each is randomized separately, so the select lands in the extending class

        // If a randc, make a VlRandC object to hold the state
        if (!varp->isRandC()) return nullptr;

        uint64_t items = 0;
        if (AstEnumDType* const enumDtp = VN_CAST(varp->dtypep()->skipRefToEnump(), EnumDType)) {
            items = static_cast<uint64_t>(enumDtp->itemCount());
        } else if (AstBasicDType* const basicp = varp->dtypep()->skipRefp()->basicp()) {
            if (basicp->width() > 32) {
                varp->v3error("Maximum implemented width for randc is 32 bits, "
                              << varp->prettyNameQ() << " is " << basicp->width() << " bits");
                varp->rand(VRandAttr::RAND);
                return nullptr;
            }
            items = 1ULL << basicp->width();
        } else if (AstStructDType* const dtp = VN_CAST(varp->dtypep()->skipRefp(), StructDType)) {
            UASSERT_OBJ(!dtp->packed(), dtp, "skipRef should have hidden packed before got here");
            dtp->v3error("Unpacked structs shall not be declared as randc"
                         " (IEEE 1800-2023 18.4)");
            return nullptr;
        } else {
            varp->v3fatalSrc("Unexpected randc variable dtype");
        }
        AstCDType* const newdtp = findVlRandCDType(varp->fileline(), items);
        AstVar* const newp
            = new AstVar{varp->fileline(), VVarType::MEMBER, varp->name() + "__Vrandc", newdtp};
        newp->isInternal(true);
        m_randcStateVars.insert(newp);
        classp->addStmtsp(newp);
        UINFO(9, "created " << varp);
        return newp;
    }
    AstNodeStmt* createArrayForeachLoop(FileLine* const fl, AstNodeDType* const dtypep,
                                        AstNodeExpr* exprp, AstVar* const outputVarp) {
        AstNodeDType* tempDTypep = dtypep;
        AstVar* randLoopIndxp = nullptr;
        auto createLoopIndex = [&](AstNodeDType* tempDTypep) {
            if (VN_IS(tempDTypep, AssocArrayDType)) {
                return new AstVar{fl, VVarType::VAR, m_randArrayUniqueNames.get(""),
                                  VN_AS(tempDTypep, AssocArrayDType)->keyDTypep()};
            }
            return new AstVar{fl, VVarType::VAR, m_randArrayUniqueNames.get(""),
                              dtypep->findBasicDType(VBasicDTypeKwd::UINT32)};
        };
        AstNodeExpr* tempElementp = nullptr;
        while (tempDTypep->isNonPackedArray()) {
            AstVar* const newRandLoopIndxp = createLoopIndex(tempDTypep);
            randLoopIndxp = AstNode::addNext(randLoopIndxp, newRandLoopIndxp);
            AstNodeExpr* const tempExprp = tempElementp ? tempElementp : exprp;
            AstVarRef* const tempRefp = new AstVarRef{fl, newRandLoopIndxp, VAccess::READ};
            if (VN_IS(tempDTypep, DynArrayDType)) {
                tempElementp
                    = new AstCMethodHard{fl, tempExprp, VCMethod::ARRAY_AT_WRITE, tempRefp};
            } else if (VN_IS(tempDTypep, UnpackArrayDType)) {
                AstNodeArrayDType* const aryDTypep = VN_CAST(tempDTypep, NodeArrayDType);
                // Adjust the bitp to ensure it covers all possible indices
                tempElementp = new AstArraySel{
                    fl, tempExprp,
                    new AstSel{
                        fl,
                        new AstSub{fl, tempRefp,
                                   new AstConst{fl, static_cast<uint32_t>(aryDTypep->lo())}},
                        new AstConst{fl, 0}, V3Number::log2b(aryDTypep->hi()) + 1}};
            } else if (VN_IS(tempDTypep, AssocArrayDType)) {
                tempElementp = new AstAssocSel{fl, tempExprp, tempRefp};
            } else if (VN_IS(tempDTypep, QueueDType)) {
                tempElementp
                    = new AstCMethodHard{fl, tempExprp, VCMethod::DYN_AT_WRITE_APPEND, tempRefp};
            }
            tempElementp->dtypep(tempDTypep->subDTypep());
            tempDTypep = tempDTypep->virtRefDTypep();
        }

        AstForeachHeader* const headerp
            = new AstForeachHeader{fl, exprp->cloneTree(false), randLoopIndxp};
        AstNodeStmt* const randStmtsp = newRandStmtsp(fl, tempElementp, nullptr, outputVarp);
        // TODO: we should just not clone in 'newRandStmtsp' if not necessary
        if (!tempElementp->backp()) VL_DO_DANGLING(pushDeletep(tempElementp), tempElementp);
        return new AstForeach{fl, headerp, randStmtsp};
    }
    AstNodeStmt* newRandStmtsp(FileLine* fl, AstNodeExpr* exprp, AstVar* randcVarp,
                               AstVar* const outputVarp, int offset = 0,
                               AstMemberDType* memberp = nullptr) {
        AstNodeDType* const memberDtp
            = memberp ? memberp->subDTypep()->skipRefp() : exprp->dtypep()->skipRefp();
        if (const auto* const structDtp = VN_CAST(memberDtp, StructDType)) {
            AstNodeStmt* stmtsp = nullptr;
            if (structDtp->packed()) offset += memberp ? memberp->lsb() : 0;
            for (AstMemberDType* smemberp = structDtp->membersp(); smemberp;
                 smemberp = VN_AS(smemberp->nextp(), MemberDType)) {
                AstNodeStmt* randp = nullptr;
                if (structDtp->packed()) {
                    randp = newRandStmtsp(fl, stmtsp ? exprp->cloneTree(false) : exprp, nullptr,
                                          outputVarp, offset, smemberp);
                } else {
                    AstStructSel* structSelp
                        = new AstStructSel{fl, exprp->cloneTree(false), smemberp->name()};
                    structSelp->dtypep(smemberp->childDTypep());
                    if (!structSelp->dtypep()) structSelp->dtypep(smemberp->subDTypep());
                    randp = newRandStmtsp(fl, structSelp, nullptr, outputVarp);
                }
                stmtsp = AstNode::addNextNull(stmtsp, randp);
            }
            return stmtsp;
        } else if (const auto* const unionDtp = VN_CAST(memberDtp, UnionDType)) {
            if (!unionDtp->packed()) {
                unionDtp->v3error("Unpacked unions shall not be declared as rand or randc."
                                  " (IEEE 1800-2023 18.4)");
                return nullptr;
            }
            AstMemberDType* const firstMemberp = unionDtp->membersp();
            return newRandStmtsp(fl, exprp, nullptr, outputVarp, offset, firstMemberp);
        } else if (const AstClassRefDType* const classRefDtp = VN_CAST(memberDtp, ClassRefDType)) {
            AstFunc* const memberFuncp
                = V3Randomize::newRandomizeFunc(m_memberMap, classRefDtp->classp());
            AstMethodCall* const callp = new AstMethodCall{fl, exprp, "randomize"};
            callp->taskp(memberFuncp);
            callp->dtypeFrom(memberFuncp);
            m_nestedRandomizeCalls.insert(callp);
            AstAssign* const assignp = new AstAssign{
                fl, new AstVarRef{fl, outputVarp, VAccess::WRITE},
                new AstAnd{fl, new AstVarRef{fl, outputVarp, VAccess::READ}, callp}};
            return new AstIf{
                fl, new AstNeq{fl, exprp->cloneTree(false), new AstConst{fl, AstConst::Null{}}},
                assignp};
        } else if (AstDynArrayDType* const dynarrayDtp = VN_CAST(memberDtp, DynArrayDType)) {
            return createArrayForeachLoop(fl, dynarrayDtp, exprp, outputVarp);
        } else if (AstQueueDType* const queueDtp = VN_CAST(memberDtp, QueueDType)) {
            return createArrayForeachLoop(fl, queueDtp, exprp, outputVarp);
        } else if (AstUnpackArrayDType* const unpackarrayDtp
                   = VN_CAST(memberDtp, UnpackArrayDType)) {
            return createArrayForeachLoop(fl, unpackarrayDtp, exprp, outputVarp);
        } else if (AstAssocArrayDType* const assocarrayDtp = VN_CAST(memberDtp, AssocArrayDType)) {
            return createArrayForeachLoop(fl, assocarrayDtp, exprp, outputVarp);
        } else {
            AstNodeExpr* valp;
            AstBegin* enumBeginp = nullptr;
            if (AstEnumDType* const enumDtp = VN_CAST(memberp ? memberp->subDTypep()->subDTypep()
                                                              : exprp->dtypep()->subDTypep(),
                                                      EnumDType)) {
                AstVarRef* const tabRefp
                    = new AstVarRef{fl, enumValueTabp(enumDtp), VAccess::READ};
                tabRefp->classOrPackagep(v3Global.rootp()->dollarUnitPkgAddp());
                AstVar* const indexp = new AstVar{fl, VVarType::BLOCKTEMP, "__VenumIndex",
                                                  exprp->findBasicDType(VBasicDTypeKwd::UINT32)};
                // A wide enum table access is emitted one word at a time.  Keep the random table
                // index in a temporary so every word comes from the same enum value.
                indexp->noSubst(true);
                AstNodeExpr* const randp
                    = newRandValue(fl, randcVarp, exprp->findBasicDType(VBasicDTypeKwd::UINT32));
                AstNodeExpr* const moddivp = new AstModDiv{
                    fl, randp, new AstConst{fl, static_cast<uint32_t>(enumDtp->itemCount())}};
                // This expression selects an entry from the enum value table.  Its type is an
                // array index, not the enum's underlying type (which can be arbitrarily wide).
                moddivp->dtypeSetUInt32();
                AstNode* const prepStmtsp = AstNode::addNext<AstNode, AstNode>(
                    indexp, new AstAssign{fl, new AstVarRef{fl, indexp, VAccess::WRITE}, moddivp});
                enumBeginp = new AstBegin{fl, "", prepStmtsp, false};
                valp = new AstArraySel{fl, tabRefp, new AstVarRef{fl, indexp, VAccess::READ}};
            } else {
                valp
                    = newRandValue(fl, randcVarp, (memberp ? memberp->dtypep() : exprp->dtypep()));
            }
            AstNodeExpr* const lhsp
                = memberp ? static_cast<AstNodeExpr*>(
                                new AstSel{fl, exprp, offset + memberp->lsb(), memberp->width()})
                          : exprp;
            AstAssign* assignp = new AstAssign{fl, lhsp, valp};
            AstVar* varp = nullptr;
            exprp->exists([&](const AstVarRef* varrefp) {
                if (varrefp->access().isWriteOrRW()) varp = varrefp->varp();
                return varp != nullptr;
            });
            AstNodeStmt* const stmtsp
                = enumBeginp ? static_cast<AstNodeStmt*>(enumBeginp) : assignp;
            if (enumBeginp) enumBeginp->addStmtsp(assignp);
            return wrapIfRandMode(VN_AS(m_modp, Class), varp, stmtsp, lhsp);
        }
    }
    AstNodeExpr* newRandValue(FileLine* const fl, AstVar* const randcVarp,
                              AstNodeDType* const dtypep) {
        if (randcVarp) {
            AstCExpr* const cexprp = new AstCExpr{fl};
            cexprp->add(new AstVarRef{fl, randcVarp, VAccess::READWRITE});
            cexprp->add(".randomize(__Vm_rng)");
            cexprp->dtypep(dtypep);
            return cexprp;
        }

        return new AstRandRNG{fl, dtypep};
    }
    // V3Task needs generated loop declarations at task scope, including loops
    // nested under mode/identity guards or inside aggregate-member traversal.
    void lowerRandomizeLoops(AstNodeFTask* const taskp, AstNode* const bodyp,
                             const string& prefix) {
        std::vector<AstForeach*> loops;
        bodyp->foreach([&](AstForeach* const loopp) { loops.push_back(loopp); });
        for (auto it = loops.rbegin(); it != loops.rend(); ++it)
            V3Begin::convertToWhile(*it, m_foreachHelperNames);
        std::vector<AstVar*> locals;
        bodyp->foreach([&](AstVar* const varp) {
            if (!varp->isIO() && !varp->isFuncReturn()) locals.push_back(varp);
        });
        V3UniqueNames names{prefix};
        for (AstVar* const varp : locals) {
            varp->name(names.get(""));
            varp->funcLocal(true);
            AstNode* const firstp = taskp->stmtsp();
            if (varp != firstp) firstp->addHereThisAsNext(varp->unlinkFrBack());
        }
    }
    AstNode* newClearFourstateValuep(AstNodeExpr* const valuep) {
        FileLine* const fl = valuep->fileline();
        AstNodeDType* const dtypep = valuep->dtypep()->skipRefp();
        if (dtypep->isNonPackedArray()) {
            AstVar* const indexp = new AstVar{fl, VVarType::BLOCKTEMP, "__VfourstateClearIndex",
                                              VN_IS(dtypep, AssocArrayDType)
                                                  ? VN_AS(dtypep, AssocArrayDType)->keyDTypep()
                                                  : dtypep->findBasicDType(VBasicDTypeKwd::INT)};
            indexp->funcLocal(true);
            indexp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVarRef* const indexRefp = new AstVarRef{fl, indexp, VAccess::READ};
            AstNodeExpr* elementp = nullptr;
            if (AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
                elementp = new AstArraySel{
                    fl, valuep->cloneTree(false),
                    new AstSub{fl, indexRefp,
                               new AstConst{fl, static_cast<uint32_t>(arrayp->lo())}}};
            } else if (VN_IS(dtypep, AssocArrayDType)) {
                elementp = new AstAssocSel{fl, valuep->cloneTree(false), indexRefp};
            } else {
                elementp = new AstCMethodHard{fl, valuep->cloneTree(false),
                                              VCMethod::ARRAY_AT_WRITE, indexRefp};
            }
            elementp->dtypep(dtypep->subDTypep());
            AstNode* const bodyp = newClearFourstateValuep(elementp);
            if (!bodyp) {
                pushDeletep(valuep);
                pushDeletep(indexp);
                return nullptr;
            }
            return new AstForeach{fl, new AstForeachHeader{fl, valuep, indexp}, bodyp};
        }
        if (!dtypep->isIntegralOrPacked() || !dtypep->isFourstate()) {
            pushDeletep(valuep);
            return nullptr;
        }
        AstNodeExpr* const readp = valuep->cloneTree(false);
        readp->foreach([](AstNodeVarRef* const refp) { refp->access(VAccess::READ); });
        valuep->foreach([](AstNodeVarRef* const refp) { refp->access(VAccess::WRITE); });
        AstCastWrap* const castp = new AstCastWrap{fl, readp};
        castp->dtypep(
            valuep->findBitDType(dtypep->width(), dtypep->widthMin(), dtypep->numeric()));
        castp->didWidth(true);
        castp->fourstateRawValue(true);
        return new AstAssign{fl, valuep, castp};
    }
    AstCDType* checkpointDtypep(FileLine* const fl) {
        if (!m_checkpointDtypep) {
            m_checkpointDtypep = new AstCDType{fl, "VlRandomizeTxn"};
            v3Global.rootp()->typeTablep()->addTypesp(m_checkpointDtypep);
        }
        return m_checkpointDtypep;
    }
    AstCMethodHard* checkpointMethodp(AstVar* const txnp, VCMethod method,
                                      AstNodeExpr* const argp) {
        AstCMethodHard* const callp = new AstCMethodHard{
            txnp->fileline(), new AstVarRef{txnp->fileline(), txnp, VAccess::READWRITE}, method,
            argp};
        if (method == VCMethod::RANDOMIZE_TXN_ENTER)
            callp->dtypeSetBit();
        else
            callp->dtypeSetVoid();
        return callp;
    }
    AstNode* checkpointValuep(AstNodeExpr* const valuep, AstVar* const txnp,
                              bool saveStorage = true) {
        FileLine* const fl = valuep->fileline();
        AstNodeDType* const dtypep = valuep->dtypep()->skipRefp();
        if (AstClassRefDType* const classDtp = VN_CAST(dtypep, ClassRefDType)) {
            AstTask* const taskp = getCreateCheckpointTask(classDtp->classp());
            AstMethodCall* const callp = new AstMethodCall{fl, valuep, taskp->name()};
            callp->taskp(taskp);
            callp->dtypeSetVoid();
            callp->addArgsp(new AstArg{fl, "", new AstVarRef{fl, txnp, VAccess::READWRITE}});
            return new AstIf{
                fl, new AstNeq{fl, valuep->cloneTree(false), new AstConst{fl, AstConst::Null{}}},
                callp->makeStmt()};
        }
        AstNode* stmtsp
            = saveStorage
                  ? checkpointMethodp(txnp, VCMethod::RANDOMIZE_TXN_SAVE, valuep)->makeStmt()
                  : nullptr;
        // An enclosing aggregate snapshot already owns this storage. Saving its
        // elements separately would retain references invalidated by a resize.
        // Objects reached through handles still need independent field snapshots.
        if (!saveStorage) pushDeletep(valuep);
        if (!hasRandClassType(dtypep)) return stmtsp;
        if (AstStructDType* const structp = VN_CAST(dtypep, StructDType)) {
            for (AstMemberDType* memberp = structp->membersp(); memberp;
                 memberp = VN_AS(memberp->nextp(), MemberDType)) {
                if (!hasRandClassType(memberp->subDTypep())) continue;
                AstStructSel* const selp
                    = new AstStructSel{fl, valuep->cloneTree(false), memberp->name()};
                selp->dtypep(memberp->subDTypep());
                stmtsp = AstNode::addNextNull(stmtsp, checkpointValuep(selp, txnp, false));
            }
            return stmtsp;
        }
        // Saving a container preserves its shape and keeps handles, but the objects
        // they name need their own field snapshots. Iterate only existing elements.
        AstVar* const indexp = new AstVar{fl, VVarType::BLOCKTEMP, "__VcheckpointIndex",
                                          VN_IS(dtypep, AssocArrayDType)
                                              ? VN_AS(dtypep, AssocArrayDType)->keyDTypep()
                                              : dtypep->findBasicDType(VBasicDTypeKwd::INT)};
        indexp->funcLocal(true);
        indexp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVarRef* const indexRefp = new AstVarRef{fl, indexp, VAccess::READ};
        AstNodeExpr* elementp = nullptr;
        if (AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
            elementp = new AstArraySel{
                fl, valuep->cloneTree(false),
                new AstSub{fl, indexRefp, new AstConst{fl, static_cast<uint32_t>(arrayp->lo())}}};
        } else if (VN_IS(dtypep, AssocArrayDType)) {
            elementp = new AstAssocSel{fl, valuep->cloneTree(false), indexRefp};
        } else {
            elementp = new AstCMethodHard{fl, valuep->cloneTree(false), VCMethod::ARRAY_AT_WRITE,
                                          indexRefp};
        }
        elementp->dtypep(dtypep->subDTypep());
        AstNode* const bodyp = checkpointValuep(elementp, txnp, false);
        return AstNode::addNextNull(
            stmtsp,
            new AstForeach{fl, new AstForeachHeader{fl, valuep->cloneTree(false), indexp}, bodyp});
    }
    AstTask* getCreateCheckpointTask(AstClass* const classp) {
        const auto found = m_checkpointTasks.find(classp);
        if (found != m_checkpointTasks.end()) return found->second;
        FileLine* const fl = classp->fileline();
        AstTask* const taskp = new AstTask{fl, "__VrandCheckpoint", nullptr};
        taskp->classMethod(true);
        taskp->isVirtual(true);
        classp->addMembersp(taskp);
        m_memberMap.insert(classp, taskp);
        m_checkpointTasks.emplace(classp, taskp);  // Before recursing into rand objects
        AstVar* const txnp = new AstVar{fl, VVarType::VAR, "__Vtxn", checkpointDtypep(fl)};
        txnp->direction(VDirection::REF);
        txnp->funcLocal(true);
        txnp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        taskp->addStmtsp(txnp);
        AstClassRefDType* const thisDtp = new AstClassRefDType{fl, classp, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(thisDtp);
        AstIf* const oncep = new AstIf{fl, checkpointMethodp(txnp, VCMethod::RANDOMIZE_TXN_ENTER,
                                                             new AstThisRef{fl, thisDtp})};
        taskp->addStmtsp(oncep);
        classp->foreachMember([&](AstClass* const ownerp, AstVar* const varp) {
            if (!varp->rand().isRandomizable() && !m_randcStateVars.count(varp)) return;
            oncep->addThensp(
                checkpointValuep(new AstVarRef{fl, ownerp, varp, VAccess::READWRITE}, txnp));
            if (AstVar* const sizep = VN_CAST(varp->user4p(), Var)) {
                oncep->addThensp(
                    checkpointMethodp(txnp, VCMethod::RANDOMIZE_TXN_SAVE,
                                      new AstVarRef{fl, VN_AS(sizep->user2p(), NodeModule), sizep,
                                                    VAccess::READWRITE})
                        ->makeStmt());
            }
        });
        if (AstVar* const genp = getRandomGenerator(classp)) {
            AstCMethodHard* const savep = new AstCMethodHard{
                fl, new AstVarRef{fl, VN_AS(genp->user2p(), NodeModule), genp, VAccess::READWRITE},
                VCMethod::RANDOMIZER_SAVE_STATE, new AstVarRef{fl, txnp, VAccess::READWRITE}};
            savep->dtypeSetVoid();
            oncep->addThensp(savep->makeStmt());
        }
        lowerRandomizeLoops(taskp, oncep, "__Vcheckpoint");
        return taskp;
    }
    void implementCheckpoints(AstNetlist* const netlistp) {
        if (v3Global.opt.outputGroupsLibrary() > 0) {
            // A future inline randomizer may need rollback through any library handle,
            // including a base with no rand fields. Reserve the virtual snapshot slot before
            // examining current call sites, after all randc state and size fields exist.
            netlistp->foreach([&](AstClass* const classp) {
                if (EmitCUtil::modInLibrary(classp)) getCreateCheckpointTask(classp);
            });
        }
        for (const CheckpointFunction& function : m_checkpointFunctions) {
            FileLine* const fl = function.funcp->fileline();
            AstVar* const txnp
                = new AstVar{fl, VVarType::BLOCKTEMP, "__Vtxn", checkpointDtypep(fl)};
            txnp->funcLocal(true);
            txnp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstClassRefDType* const thisDtp = new AstClassRefDType{fl, function.classp, nullptr};
            netlistp->typeTablep()->addTypesp(thisDtp);
            AstTask* const taskp = getCreateCheckpointTask(function.classp);
            AstMethodCall* const savep
                = new AstMethodCall{fl, new AstThisRef{fl, thisDtp}, taskp->name()};
            savep->taskp(taskp);
            savep->dtypeSetVoid();
            savep->addArgsp(new AstArg{fl, "", new AstVarRef{fl, txnp, VAccess::READWRITE}});
            txnp->AstNode::addNext(savep->makeStmt());
            if (function.afterPrep)
                function.afterPrep->addNextHere(txnp);
            else
                function.funcp->stmtsp()->addHereThisAsNext(txnp);
            function.beforePostp->addNextHere(
                checkpointMethodp(txnp, VCMethod::RANDOMIZE_TXN_FINISH,
                                  new AstVarRef{fl, function.resultp, VAccess::READ})
                    ->makeStmt());
        }
        // A snapshot through a base handle must include the dynamic type's random
        // fields. Populate overrides after all randc state variables have been made.
        std::vector<AstClass*> classes;
        netlistp->foreach([&](AstClass* const classp) { classes.push_back(classp); });
        for (AstClass* const classp : classes) {
            for (AstClass* basep = classp; basep;
                 basep = basep->extendsp() ? basep->extendsp()->classp() : nullptr) {
                if (m_checkpointTasks.count(basep)) {
                    getCreateCheckpointTask(classp);
                    break;
                }
            }
        }
    }
    static void guardPostCallbacks(AstNode* const anchorp, AstVar* const resultp,
                                   AstVar* const nestedp = nullptr) {
        AstNode* const postsp = anchorp->nextp();
        if (!postsp) return;
        postsp->unlinkFrBackWithNext();
        FileLine* const fl = anchorp->fileline();
        AstNodeExpr* condp
            = new AstNeq{fl, new AstVarRef{fl, resultp, VAccess::READ}, new AstConst{fl, 0}};
        if (nestedp) {
            condp = new AstLogAnd{fl, condp,
                                  new AstLogNot{fl, new AstVarRef{fl, nestedp, VAccess::READ}}};
        }
        anchorp->addNextHere(new AstIf{fl, condp, postsp});
    }
    // Find pre_randomize/post_randomize task in class hierarchy (walks extendsp chain)
    AstTask* findPrePostTask(AstClass* classp, const string& name) {
        for (AstClass* cp = classp; cp; cp = cp->extendsp() ? cp->extendsp()->classp() : nullptr) {
            if (AstTask* const taskp = VN_CAST(m_memberMap.findMember(cp, name), Task)) {
                return taskp;
            }
        }
        return nullptr;
    }
    void addPrePostCall(AstClass* const classp, AstNodeFTask* const funcp, const string& name) {
        if (AstTask* const userFuncp = findPrePostTask(classp, name)) {
            AstTaskRef* const callp = new AstTaskRef{userFuncp->fileline(), userFuncp};
            funcp->addStmtsp(callp->makeStmt());
        }
    }
    // Per-class virtual wrapper that invokes the class's effective
    // pre_randomize/post_randomize. IEEE 1800-2023 18.6.2: pre_randomize and
    // post_randomize "appear to behave as virtual methods" because randomize()
    // is virtual. The inline `randomize() with` path builds a non-virtual
    // function on the static handle type, so it dispatches pre/post through
    // this wrapper to reach the dynamic type's override.
    AstTask* getCreatePrePostCallback(AstClass* const classp, const string& which) {
        const string name = "__V" + which;
        if (AstTask* const existingp = VN_CAST(m_memberMap.findMember(classp, name), Task)) {
            return existingp;
        }
        AstTask* const taskp = new AstTask{classp->fileline(), name, nullptr};
        taskp->classMethod(true);
        taskp->isVirtual(classp->isExtended() || m_stablePrePostClasses.count(classp));
        classp->addMembersp(taskp);
        m_memberMap.insert(classp, taskp);
        addPrePostCall(classp, taskp, which);
        return taskp;
    }
    // Build the virtual pre/post wrappers across classp's whole hierarchy so a
    // `randomize() with` through a base handle dispatches to a derived
    // override. Returns whether a pre/post wrapper exists anywhere in the
    // hierarchy (cached per static handle type).
    std::pair<bool, bool> buildPrePostVirtualWrappers(AstClass* const classp) {
        if (m_stablePrePostClasses.count(classp)) return {true, true};
        const auto cachedIt = m_prePostWrap.find(classp);
        if (cachedIt != m_prePostWrap.end()) return cachedIt->second;
        std::vector<AstClass*> hierp{classp};
        v3Global.rootp()->foreach([&](AstClass* subp) {
            if (subp != classp && AstClass::isClassExtendedFrom(subp, classp))
                hierp.push_back(subp);
        });
        bool hasPre = false;
        bool hasPost = false;
        for (AstClass* const cp : hierp) {
            if (findPrePostTask(cp, "pre_randomize")) {
                getCreatePrePostCallback(cp, "pre_randomize");
                hasPre = true;
            }
            if (findPrePostTask(cp, "post_randomize")) {
                getCreatePrePostCallback(cp, "post_randomize");
                hasPost = true;
            }
        }
        // Ensure the static handle type owns the slot whenever a subclass
        // overrides, so the virtual call resolves on a base handle.
        if (hasPre) getCreatePrePostCallback(classp, "pre_randomize");
        if (hasPost) getCreatePrePostCallback(classp, "post_randomize");
        const std::pair<bool, bool> result{hasPre, hasPost};
        m_prePostWrap.emplace(classp, result);
        return result;
    }
    void addVirtualPrePostCall(AstFunc* const randomizeFuncp, AstClass* const classp,
                               const string& which) {
        FileLine* const fl = classp->fileline();
        AstTask* const wrapperp = getCreatePrePostCallback(classp, which);
        AstClassRefDType* const refDTypep = new AstClassRefDType{fl, classp, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(refDTypep);
        AstMethodCall* const callp
            = new AstMethodCall{fl, new AstThisRef{fl, refDTypep}, wrapperp->name(), nullptr};
        callp->taskp(wrapperp);
        callp->dtypeSetVoid();
        randomizeFuncp->addStmtsp(callp->makeStmt());
    }
    // Check if a class (including inherited members) has any rand class-type members
    bool classHasRandClassMembers(AstClass* classp) {
        return classp->existsMember([](const AstClass*, const AstVar* varp) {
            if (!varp->rand().isRandomizable()) return false;
            return hasRandClassType(varp->dtypep());
        });
    }
    bool hierarchyHasRandClassMembers(AstClass* const classp) {
        const auto found = m_hierarchyRandClassMembers.find(classp);
        if (found != m_hierarchyRandClassMembers.end()) return found->second;
        bool has = classHasRandClassMembers(classp);
        v3Global.rootp()->foreach([&](AstClass* const derivedp) {
            if (AstClass::isClassExtendedFrom(derivedp, classp)
                && classHasRandClassMembers(derivedp))
                has = true;
        });
        m_hierarchyRandClassMembers.emplace(classp, has);
        return has;
    }
    // True if this class owns a global constraint: a member-select chain rooted
    // at a rand class-typed handle reaching into a sub-object.
    bool classOwnsGlobalConstraint(AstClass* const classp) {
        bool ownsAny = false;
        classp->foreachMember([&](const AstClass*, const AstConstraint* constrp) {
            bool owns = m_globalConstraints.count(constrp);
            constrp->foreach([&](const AstMemberSel* memberSelp) {
                const AstNode* rootp = memberSelp->fromp();
                while (const AstMemberSel* const sp = VN_CAST(rootp, MemberSel))
                    rootp = sp->fromp();
                if (const AstVarRef* const refp = VN_CAST(rootp, VarRef)) {
                    if (VN_IS(refp->varp()->dtypep()->skipRefp(), ClassRefDType)) owns = true;
                }
            });
            if (owns) m_globalConstraints.insert(constrp);
            ownsAny |= owns;
        });
        return ownsAny;
    }
    // Get or create __VrandCb_pre/__VrandCb_post task for nested callbacks
    AstTask* getCreateNestedCallbackTask(AstClass* classp, const string& suffix) {
        const string name = "__VrandCb_" + suffix;
        AstTask* taskp = VN_CAST(m_memberMap.findMember(classp, name), Task);
        if (taskp) return taskp;
        taskp = new AstTask{classp->fileline(), name, nullptr};
        taskp->classMethod(true);
        taskp->isVirtual(true);
        classp->addMembersp(taskp);
        m_memberMap.insert(classp, taskp);
        return taskp;
    }
    AstNodeStmt* nestedCallbackValuep(AstNodeExpr* const valuep, AstClass* const classp,
                                      const string& cbName) {
        FileLine* const fl = valuep->fileline();
        AstNodeDType* const dtypep = valuep->dtypep()->skipRefp();
        if (AstStructDType* const structp = VN_CAST(dtypep, StructDType)) {
            AstNodeStmt* stmtsp = nullptr;
            for (AstMemberDType* memberp = structp->membersp(); memberp;
                 memberp = VN_AS(memberp->nextp(), MemberDType)) {
                if (!hasRandClassType(memberp->subDTypep())) continue;
                AstStructSel* const selp
                    = new AstStructSel{fl, valuep->cloneTree(false), memberp->name()};
                selp->dtypep(memberp->subDTypep());
                stmtsp = AstNode::addNextNull(stmtsp, nestedCallbackValuep(selp, classp, cbName));
            }
            VL_DO_DANGLING(pushDeletep(valuep), valuep);
            return stmtsp;
        } else if (dtypep->isNonPackedArray()) {
            AstVar* const indexp = new AstVar{fl, VVarType::BLOCKTEMP, "__VcallbackIndex",
                                              VN_IS(dtypep, AssocArrayDType)
                                                  ? VN_AS(dtypep, AssocArrayDType)->keyDTypep()
                                                  : dtypep->findBasicDType(VBasicDTypeKwd::INT)};
            indexp->funcLocal(true);
            indexp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVarRef* const refp = new AstVarRef{fl, indexp, VAccess::READ};
            AstNodeExpr* elementp;
            if (AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
                elementp = new AstArraySel{
                    fl, valuep->cloneTree(false),
                    new AstSub{fl, refp, new AstConst{fl, static_cast<uint32_t>(arrayp->lo())}}};
            } else if (VN_IS(dtypep, AssocArrayDType)) {
                elementp = new AstAssocSel{fl, valuep->cloneTree(false), refp};
            } else {
                elementp = new AstCMethodHard{fl, valuep->cloneTree(false),
                                              VCMethod::ARRAY_AT_WRITE, refp};
            }
            elementp->dtypep(dtypep->subDTypep());
            AstNode* const bodyp = nestedCallbackValuep(elementp, classp, cbName);
            return new AstForeach{fl, new AstForeachHeader{fl, valuep, indexp}, bodyp};
        } else {
            const AstClassRefDType* const classRefp = VN_CAST(dtypep, ClassRefDType);
            if (!classRefp || classRefp->classp() == classp) {
                VL_DO_DANGLING(pushDeletep(valuep), valuep);
                return nullptr;
            }
            AstClass* const memberClassp = classRefp->classp();

            // Force-visit member class if not yet processed
            if (memberClassp->user1()) {
                iterate(memberClassp);
                m_writtenVars.clear();
            }

            AstNode* stmtsp = nullptr;

            // 1. Call member.pre/post_randomize() if exists in hierarchy
            const auto wrappers = buildPrePostVirtualWrappers(memberClassp);
            if (cbName == "pre_randomize" ? wrappers.first : wrappers.second) {
                AstTask* const userFuncp = getCreatePrePostCallback(memberClassp, cbName);
                AstMethodCall* const callp
                    = new AstMethodCall{fl, valuep->cloneTree(false), userFuncp->name()};
                callp->taskp(userFuncp);
                callp->dtypeSetVoid();
                stmtsp = AstNode::addNext(stmtsp, callp->makeStmt());
            }

            // 2. Call member.__VrandCb_pre/post() for deeper recursion
            if (hierarchyHasRandClassMembers(memberClassp)) {
                const string suffix = (cbName == "pre_randomize") ? "pre" : "post";
                AstTask* const nestedTaskp = getCreateNestedCallbackTask(memberClassp, suffix);
                AstMethodCall* const recurseCallp
                    = new AstMethodCall{fl, valuep->cloneTree(false), nestedTaskp->name()};
                recurseCallp->taskp(nestedTaskp);
                recurseCallp->dtypeSetVoid();
                stmtsp = AstNode::addNext(stmtsp, recurseCallp->makeStmt());
            }

            if (!stmtsp) {
                VL_DO_DANGLING(pushDeletep(valuep), valuep);
                return nullptr;
            }

            // Wrap in null check
            return new AstIf{fl, new AstNeq{fl, valuep, new AstConst{fl, AstConst::Null{}}},
                             stmtsp};
        }
    }
    // Pre callbacks precede the parent solve, including objects held in arrays.
    // Internal child solves do not repeat callbacks or publish premature posts.
    void populateNestedCallbackTask(AstTask* const callbackTaskp, AstClass* const classp,
                                    const string& cbName) {
        // Inline randomizers may request this body before the class randomizer is lowered.
        if (!m_populatedNestedCallbacks.emplace(callbackTaskp).second) return;
        FileLine* const fl = classp->fileline();
        classp->foreachMember([&](AstClass* ownerClassp, AstVar* memberVarp) {
            if (!memberVarp->rand().isRandomizable()) return;
            if (!hasRandClassType(memberVarp->dtypep())) return;
            AstNodeStmt* const stmtp = nestedCallbackValuep(
                new AstVarRef{fl, ownerClassp, memberVarp, VAccess::WRITE}, classp, cbName);
            if (stmtp) callbackTaskp->addStmtsp(wrapIfRandMode(classp, memberVarp, stmtp));
        });
        lowerRandomizeLoops(callbackTaskp, callbackTaskp, "__Vcallback");
    }
    AstTask* newSetupConstraintTask(AstClass* const nodep, const std::string& name) {
        AstTask* const taskp = new AstTask{nodep->fileline(), name + "_setup_constraint", nullptr};
        taskp->classMethod(true);
        nodep->addMembersp(taskp);
        return taskp;
    }
    AstTask* newResizeConstrainedArrayTask(AstClass* const nodep, const std::string& name) {
        AstTask* const taskp
            = new AstTask{nodep->fileline(), name + "_resize_constrained_array", nullptr};
        taskp->classMethod(true);
        nodep->addMembersp(taskp);
        return taskp;
    }
    AstNodeStmt* implementConstraintsClear(FileLine* const fileline, AstVar* const genp) {
        AstCMethodHard* const clearp = new AstCMethodHard{
            fileline,
            new AstVarRef{fileline, VN_AS(genp->user2p(), NodeModule), genp, VAccess::READWRITE},
            VCMethod::RANDOMIZER_CLEARCONSTRAINTS};
        clearp->dtypeSetVoid();
        return clearp->makeStmt();
    }
    AstNodeStmt* implementConstraintsClearAll(FileLine* const fileline, AstVar* const genp) {
        AstCMethodHard* const clearp = new AstCMethodHard{
            fileline,
            new AstVarRef{fileline, VN_AS(genp->user2p(), NodeModule), genp, VAccess::READWRITE},
            VCMethod::RANDOMIZER_CLEARALL};
        clearp->dtypeSetVoid();
        return clearp->makeStmt();
    }
    AstVar* getVarFromRef(AstNodeExpr* const exprp) {
        if (AstMemberSel* const memberSelp = VN_CAST(exprp, MemberSel)) {
            return memberSelp->varp();
        } else if (AstVarRef* const varrefp = VN_CAST(exprp, VarRef)) {
            return varrefp->varp();
        }
        exprp->v3fatalSrc("Not a MemberSel nor VarRef");
        return nullptr;  // LCOV_EXCL_LINE
    }
    // Build a reference to a rand_mode/constraint_mode dyn-array.
    // Static-mode vars live on the class package; V3Scope resolves the VarRef later.
    AstNodeExpr* makeModeVarRef(AstNodeExpr* const exprp, AstVar* const modeVarp,
                                const VAccess access) {
        if (modeVarp->lifetime().isStatic()) {
            return new AstVarRef{exprp->fileline(), VN_AS(modeVarp->user2p(), NodeModule),
                                 modeVarp, access};
        }
        if (AstMemberSel* const memberSelp = VN_CAST(exprp, MemberSel)) {
            AstMemberSel* const newMemberSelp = new AstMemberSel{
                exprp->fileline(), memberSelp->fromp()->cloneTree(false), modeVarp};
            newMemberSelp->foreach([access](AstVarRef* varrefp) { varrefp->access(access); });
            return newMemberSelp;
        }
        UASSERT_OBJ(VN_IS(exprp, VarRef), exprp, "Should be a VarRef");
        return new AstVarRef{exprp->fileline(), VN_AS(modeVarp->user2p(), Class), modeVarp,
                             access};
    }
    // Get or create a size variable for a constrained dynamic/queue/assoc array.
    // Returns the size variable. Sets wasCreated=true if a new variable was made.
    AstVar* createOrGetSizeVar(AstClass* const classp, AstVar* const arrVarp, FileLine* const fl,
                               AstNodeDType* const signed32DTypep, bool& wasCreated) {
        AstVar* sizeVarp = VN_CAST(arrVarp->user4p(), Var);
        wasCreated = false;
        if (!sizeVarp) {
            sizeVarp = new AstVar{fl, VVarType::MEMBER, "__V" + arrVarp->name() + "_size",
                                  signed32DTypep};
            sizeVarp->lifetime(arrVarp->lifetime());
            classp->addMembersp(sizeVarp);
            m_memberMap.insert(classp, sizeVarp);
            sizeVarp->user2p(classp);
            arrVarp->user4p(sizeVarp);
            wasCreated = true;
        }
        // The size is part of the array variable and shares its rand_mode state.
        sizeVarp->user1(arrVarp->user1());
        return sizeVarp;
    }
    AstNodeStmt* newSizeStateSync(FileLine* const fl, AstNodeExpr* const sizeRefp,
                                  AstNodeExpr* const arrayRefp) {
        if (AstNodeVarRef* const refp = VN_CAST(sizeRefp, NodeVarRef)) {
            refp->access(VAccess::WRITE);
        } else {
            VN_AS(sizeRefp, MemberSel)->access(VAccess::WRITE);
        }
        AstCMethodHard* const sizep = new AstCMethodHard{fl, arrayRefp, VCMethod::DYN_SIZE};
        sizep->dtypeSetInt();
        return new AstAssign{fl, sizeRefp, sizep};
    }
    // Build a size >= 0 constraint expression (signed int size must be non-negative).
    // Returns a new AstConstraintExpr with user1 bits set for solver visibility.
    AstConstraintExpr* createSizeGteZeroConstraint(FileLine* const fl, AstVar* const sizeVarp,
                                                   AstNodeExpr* derefFromp = nullptr) {
        AstNodeExpr* sizeNodeExprp = nullptr;
        if (derefFromp) {
            sizeNodeExprp = buildMemberSelExprp(derefFromp, sizeVarp);
        } else {
            sizeNodeExprp = new AstVarRef{fl, VN_AS(sizeVarp->user2p(), NodeModule), sizeVarp,
                                          VAccess::READ};
        }
        sizeNodeExprp->user1(true);
        AstGteS* const sizeGtep = new AstGteS{fl, sizeNodeExprp, new AstConst{fl, 0}};
        sizeGtep->user1(true);
        return new AstConstraintExpr{fl, sizeGtep};
    }
    AstNodeExpr* getFromp(AstNodeExpr* const exprp) {
        if (AstMemberSel* const memberSelp = VN_CAST(exprp, MemberSel)) {
            return memberSelp->fromp();
        } else if (AstMethodCall* const methodCallp = VN_CAST(exprp, MethodCall)) {
            return methodCallp->fromp();
        }
        return nullptr;
    }
    AstVar* makeTmpRandModeVar(AstNodeExpr* siblingExprp, AstVar* randModeVarp,
                               AstNode*& storeStmtspr, AstNodeStmt*& restoreStmtspr) {
        FileLine* const fl = randModeVarp->fileline();
        // Shared base-class mode arrays occur in unrelated consumers. Name their saved state
        // from the call site and module-local multiplicity, not a design-wide use count.
        const string name = v3Global.opt.outputGroupsLibrary() > 0
                                ? m_libraryModeUniqueNames.getStable(siblingExprp)
                                : m_modeUniqueNames.get(randModeVarp);
        AstVar* const randModeTmpVarp
            = new AstVar{fl, VVarType::BLOCKTEMP, name, randModeVarp->dtypep()};
        randModeTmpVarp->funcLocal(m_ftaskp);
        randModeTmpVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        storeStmtspr = AstNode::addNext(
            storeStmtspr,
            new AstAssign{fl, new AstVarRef{fl, randModeTmpVarp, VAccess::WRITE},
                          makeModeVarRef(siblingExprp, randModeVarp, VAccess::READ)});
        storeStmtspr = AstNode::addNext(
            storeStmtspr,
            makeModeSetLoop(fl, makeModeVarRef(siblingExprp, randModeVarp, VAccess::WRITE),
                            new AstConst{fl, 0}, m_ftaskp));
        restoreStmtspr = AstNode::addNext(
            restoreStmtspr,
            new AstAssign{fl, makeModeVarRef(siblingExprp, randModeVarp, VAccess::WRITE),
                          new AstVarRef{fl, randModeTmpVarp, VAccess::READ}});
        return randModeTmpVarp;
    }
    // Returns the common prefix of two hierarchical accesses, or nullptr if there is none
    // e.g. a.b.c and a.b.d -> a.b
    AstNodeExpr* sliceToCommonPrefix(AstNodeExpr* thisp, AstNodeExpr* otherp) {
        static std::vector<AstNodeExpr*> thisHier, otherHier;  // Keep around
                                                               // to avoid reallocations
        thisHier.clear();
        otherHier.clear();
        while (thisp) {
            thisHier.push_back(thisp);
            thisp = getFromp(thisp);
        }
        while (otherp) {
            otherHier.push_back(otherp);
            otherp = getFromp(otherp);
        }
        AstNodeExpr* commonp = nullptr;
        for (auto thisIt = thisHier.rbegin(), otherIt = otherHier.rbegin();
             thisIt != thisHier.rend() && otherIt != otherHier.rend(); ++thisIt, ++otherIt) {
            if ((*thisIt)->type() != (*otherIt)->type()) break;
            if (AstMemberSel* memberSelp = VN_CAST(*thisIt, MemberSel)) {
                AstMemberSel* otherMemberSelp = VN_AS(*otherIt, MemberSel);
                if (memberSelp->varp() == otherMemberSelp->varp()) {
                    commonp = memberSelp;
                    continue;
                }
            } else if (AstMethodCall* thisMethodCallp = VN_CAST(*thisIt, MethodCall)) {
                AstMethodCall* otherMethodCallp = VN_AS(*otherIt, MethodCall);
                if (thisMethodCallp->taskp() == otherMethodCallp->taskp()) {
                    commonp = thisMethodCallp;
                    continue;
                }
            } else if (AstVarRef* firstVarRefp = VN_CAST(*thisIt, VarRef)) {
                AstVarRef* secondVarRefp = VN_AS(*otherIt, VarRef);
                if (firstVarRefp->varp() == secondVarRefp->varp()) {
                    commonp = firstVarRefp;
                    continue;
                }
            }
            break;
        }
        return commonp;
    }
    // Dotted member path of a VarRef/MemberSel chain, e.g. "sc.subArr"
    static std::string memberPathName(AstNodeExpr* exprp) {
        if (AstMemberSel* const selp = VN_CAST(exprp, MemberSel)) {
            return memberPathName(selp->fromp()) + "." + selp->name();
        }
        return VN_AS(exprp, VarRef)->name();
    }
    // Returns MemberSel chain, with deepest VarRef being reference to deepestVarp
    AstNodeExpr* buildMemberSelExprp(AstNodeExpr* exprp, AstVar* deepestVarp) {
        UASSERT_OBJ(VN_IS(exprp, MemberSel) || VN_IS(exprp, VarRef), exprp,
                    "Should be MemberSel or VarRef");

        AstNodeExpr* resExprp = nullptr;
        if (const AstMemberSel* memberSelp = VN_CAST(exprp, MemberSel)) {
            resExprp = buildMemberSelExprp(memberSelp->fromp(), nullptr);
            AstVar* varp = memberSelp->varp();
            if (deepestVarp) varp = deepestVarp;
            resExprp = new AstMemberSel{exprp->fileline(), resExprp, varp};
        } else if (const AstVarRef* varRefp = VN_CAST(exprp, VarRef)) {
            AstVar* varp = varRefp->varp();
            if (deepestVarp) varp = deepestVarp;
            resExprp = new AstVarRef{exprp->fileline(), VN_AS(varp->user2p(), NodeModule), varp,
                                     VAccess::READWRITE};
        }

        resExprp->user1(true);
        return resExprp;
    }

    void addBasicRandomizeBody(AstFunc* const basicRandomizep, AstClass* const nodep,
                               AstVar* randModeVarp) {
        UINFO(9, "addBasicRTB " << nodep);
        FileLine* const fl = nodep->fileline();
        AstVar* const basicFvarp = VN_AS(basicRandomizep->fvarp(), Var);
        AstVarRef* const basicFvarRefp = new AstVarRef{fl, basicFvarp, VAccess::WRITE};
        AstConst* const beginBasicValp = new AstConst{fl, AstConst::WidthedValue{}, 32, 1};
        basicRandomizep->addStmtsp(new AstAssign{fl, basicFvarRefp, beginBasicValp});
        AstNodeFTask* const newp = VN_AS(m_memberMap.findMember(nodep, "new"), NodeFTask);
        UASSERT_OBJ(newp, nodep, "No new() in class");
        nodep->foreachMember([&](AstClass* classp, AstVar* memberVarp) {
            if (!memberVarp->rand().isRandomizable()) return;
            const RandomizeMode randMode = {.asInt = memberVarp->user1()};
            if (randMode.usesMode
                && !memberVarp->rand().isRand()) {  // Not randomizable by default
                AstCMethodHard* setp = new AstCMethodHard{
                    nodep->fileline(),
                    new AstVarRef{fl, VN_AS(randModeVarp->user2p(), NodeModule), randModeVarp,
                                  VAccess::WRITE},
                    VCMethod::ARRAY_AT_WRITE, new AstConst{nodep->fileline(), randMode.index}};
                setp->dtypeSetUInt32();
                newp->addStmtsp(new AstAssign{fl, setp, new AstConst{fl, 0}});
            }
            if (memberVarp->user3()) return;  // Handled in constraints
            const AstNodeDType* const dtypep = memberVarp->dtypep()->skipRefp();
            if (const AstClassRefDType* const classRefp = VN_CAST(dtypep, ClassRefDType)) {
                if (classRefp->classp() == nodep) {
                    memberVarp->v3warn(E_UNSUPPORTED,
                                       "Unsupported: random member variable with the "
                                       "type of the containing class");
                    return;
                }
                AstFunc* const memberFuncp
                    = memberVarp->globalConstrained()
                          ? V3Randomize::newRandomizeFunc(m_memberMap, classRefp->classp(),
                                                          BASIC_RANDOMIZE_FUNC_NAME)
                          : V3Randomize::newRandomizeFunc(m_memberMap, classRefp->classp());
                AstMethodCall* const callp
                    = memberVarp->globalConstrained()
                          ? new AstMethodCall{fl,
                                              new AstVarRef{fl, classp, memberVarp,
                                                            VAccess::WRITE},
                                              BASIC_RANDOMIZE_FUNC_NAME}
                          : new AstMethodCall{
                                fl, new AstVarRef{fl, classp, memberVarp, VAccess::WRITE},
                                "randomize"};
                callp->taskp(memberFuncp);
                callp->dtypeFrom(memberFuncp);
                if (!memberVarp->globalConstrained()) m_nestedRandomizeCalls.insert(callp);
                AstVarRef* const basicFvarRefReadp = basicFvarRefp->cloneTree(false);
                basicFvarRefReadp->access(VAccess::READ);
                AstIf* const assignIfNotNullp = new AstIf{
                    fl,
                    new AstNeq{fl, new AstVarRef{fl, classp, memberVarp, VAccess::READ},
                               new AstConst{fl, AstConst::Null{}}},
                    new AstAssign{fl, basicFvarRefp->cloneTree(false),
                                  new AstAnd{fl, basicFvarRefReadp, callp}}};
                basicRandomizep->addStmtsp(wrapIfRandMode(nodep, memberVarp, assignIfNotNullp));
            } else {
                AstVar* const randcVarp = newRandcVarsp(memberVarp, nodep);
                AstVarRef* const refp
                    = new AstVarRef{memberVarp->fileline(), classp, memberVarp, VAccess::WRITE};
                AstNodeStmt* stmtp = newRandStmtsp(fl, refp, randcVarp, basicFvarp);
                if (hasRandClassType(dtypep)) stmtp = wrapIfRandMode(nodep, memberVarp, stmtp);
                if (!refp->backp()) VL_DO_DANGLING(refp->deleteTree(), refp);
                basicRandomizep->addStmtsp(new AstBegin{fl, "", stmtp, false});
            }
        });
        lowerRandomizeLoops(basicRandomizep, basicRandomizep, "__Vrandlocal");
    }

    // Creates a lvalue reference to the randomize mode var. Called by visit(AstNodeFTaskRef*)
    AstNodeExpr* makeModeAssignLhs(FileLine* const fl, AstClass* const classp,
                                   AstNodeExpr* const fromp, AstVar* const modeVarp) {
        // For static constraint mode vars, always use VarRef (not MemberSel).
        // At this point V3Class hasn't run yet, so user2p may be nullptr.
        // Generate VarRef with classp as module; V3Scope will update varScopep later
        // when the variable is moved to the class package.
        if (modeVarp->lifetime().isStatic()) {
            // Hint owning class so V3Scope resolves from derived call sites.
            if (fromp) VL_DO_DANGLING(fromp->unlinkFrBack()->deleteTree(), fromp);
            return new AstVarRef{fl, VN_AS(modeVarp->user2p(), NodeModule), modeVarp,
                                 VAccess::WRITE};
        } else if (classp == m_modp) {
            // Called on 'this' or a member of 'this'
            return new AstVarRef{fl, VN_AS(modeVarp->user2p(), NodeModule), modeVarp,
                                 VAccess::WRITE};
        } else {
            AstMemberSel* const memberselp = new AstMemberSel{fl, fromp->unlinkFrBack(), modeVarp};
            memberselp->foreach([](AstVarRef* varrefp) { varrefp->access(VAccess::WRITE); });
            return memberselp;
        }
    }
    // Replace the node with an assignment to the mode variable. Called by visit(AstNodeFTaskRef*)
    void replaceWithModeAssign(AstNodeFTaskRef* const ftaskRefp, AstNode* const receiverp,
                               AstNodeExpr* const lhsp) {
        replaceWithModeAssignAndAppend(ftaskRefp, receiverp, lhsp, nullptr);
    }
    // Append BEFORE swap; backp()/nextp() unreliable after replaceWith.
    void replaceWithModeAssignAndAppend(AstNodeFTaskRef* const ftaskRefp, AstNode* const receiverp,
                                        AstNodeExpr* const lhsp, AstNode* const appendStmtp) {
        FileLine* const fl = ftaskRefp->fileline();
        if (ftaskRefp->argsp()) {
            UASSERT_OBJ(VN_IS(ftaskRefp->backp(), StmtExpr), ftaskRefp, "Should be a statement");
            AstNodeExpr* const rhsp = ftaskRefp->argsp()->exprp()->unlinkFrBack();
            AstNode* newStmtp = nullptr;
            if (receiverp) {
                // Called on a rand member variable/constraint. Set the variable/constraint's
                // mode
                const RandomizeMode rmode = {.asInt = receiverp->user1()};
                UASSERT_OBJ(rmode.usesMode, ftaskRefp, "Failed to set usesMode");
                AstVar* const varp = VN_CAST(receiverp, Var);
                const AstMethodCall* const callp = VN_CAST(ftaskRefp, MethodCall);
                const AstNodeExpr* const accessp = callp ? callp->fromp() : nullptr;
                if (const AstArraySel* const selp
                    = varp && accessp ? findRandModeArraySel(accessp, varp) : nullptr) {
                    AstCMethodHard* const setp
                        = new AstCMethodHard{fl, lhsp, VCMethod::ARRAY_AT_WRITE,
                                             randModeIndexp(fl, varp, selp, rmode.index)};
                    setp->dtypeSetUInt32();
                    newStmtp = new AstAssign{fl, setp, rhsp};
                } else if (varp && randModeSlots(varp) > 1) {
                    newStmtp
                        = makeModeSetLoop(fl, lhsp, rhsp, m_ftaskp, new AstConst{fl, rmode.index},
                                          new AstConst{fl, rmode.index + randModeSlots(varp)});
                } else {
                    AstCMethodHard* const setp = new AstCMethodHard{
                        fl, lhsp, VCMethod::ARRAY_AT_WRITE, new AstConst{fl, rmode.index}};
                    setp->dtypeSetUInt32();
                    newStmtp = new AstAssign{fl, setp, rhsp};
                }
            } else {
                // For rand_mode: Called on 'this' or a non-rand class instance.
                // For constraint_mode: Called on a class instance.
                // Set the rand mode of all members
                newStmtp = makeModeSetLoop(fl, lhsp, rhsp, m_ftaskp);
            }
            if (appendStmtp) newStmtp->addNext(appendStmtp);
            m_stmtp->replaceWith(newStmtp);
            pushDeletep(m_stmtp);
        } else {
            UASSERT_OBJ(receiverp, ftaskRefp, "Should have receiver");
            UASSERT_OBJ(!appendStmtp, ftaskRefp, "Append path requires arg-form rand_mode");
            const RandomizeMode rmode = {.asInt = receiverp->user1()};
            UASSERT_OBJ(rmode.usesMode, ftaskRefp, "Failed to set usesMode");
            AstVar* const varp = VN_CAST(receiverp, Var);
            const AstMethodCall* const callp = VN_CAST(ftaskRefp, MethodCall);
            const AstNodeExpr* const accessp = callp ? callp->fromp() : nullptr;
            AstCMethodHard* const setp = new AstCMethodHard{
                fl, lhsp, VCMethod::ARRAY_AT_WRITE,
                varp ? randModeIndexp(fl, varp, accessp, rmode.index)
                     : static_cast<AstNodeExpr*>(new AstConst{fl, rmode.index})};
            setp->dtypeSetUInt32();
            ftaskRefp->replaceWith(setp);
            VL_DO_DANGLING(pushDeletep(ftaskRefp), ftaskRefp);
        }
    };

    // Wrap obj.randomize() with null guard: (obj != null) ? obj.randomize() : 0
    // IEEE 1800 requires randomize() on null handle to return 0.
    // Uses user4() to prevent re-wrapping during iterateChildren.
    void wrapRandomizeCallWithNullGuard(AstNodeFTaskRef* nodep) {
        AstMethodCall* const callp = VN_CAST(nodep, MethodCall);
        if (!callp) return;
        if (callp->user4SetOnce()) return;
        FileLine* const fl = callp->fileline();
        AstAssign* capturep = nullptr;
        // A receiver function must run once even when it is considered pure. Preserve the
        // original evaluation point inside short-circuit expressions and conditional branches.
        if (!callp->fromp()->isPure()
            || callp->fromp()->exists([](const AstNodeFTaskRef*) { return true; })) {
            AstNodeExpr* const fromp = callp->fromp()->unlinkFrBack();
            AstVar* const varp = new AstVar{
                fl, VVarType::MODULETEMP, m_receiverUniqueNames.getStable(callp), fromp->dtypep()};
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            if (m_ftaskp) {
                varp->funcLocal(true);
                m_ftaskp->stmtsp()->addHereThisAsNext(varp);
            } else {
                m_modp->stmtsp()->addHereThisAsNext(varp);
            }
            capturep = new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE}, fromp};
            callp->fromp(new AstVarRef{fl, varp, VAccess::READ});
        }
        AstNodeExpr* const checkp
            = new AstNeq{fl, callp->fromp()->cloneTree(false), new AstConst{fl, AstConst::Null{}}};
        VNRelinker relinker;
        callp->unlinkFrBack(&relinker);
        AstCond* const condp = new AstCond{fl, checkp, callp, new AstConst{fl, 0}};
        condp->dtypeFrom(callp);
        relinker.relink(capturep ? new AstExprStmt{fl, capturep, condp}
                                 : static_cast<AstNodeExpr*>(condp));
    }

    // Handle inline random variable control. After this, the randomize() call has no args
    void handleRandomizeArgs(AstNodeFTaskRef* const nodep) {
        if (!nodep->argsp()) return;
        // Strip the null literal arg. V3Width already rejected mixed/non-null
        // AstConst args.
        bool hasNullArg = false;
        for (AstArg *argp = nodep->argsp(), *nextp = nullptr; argp; argp = nextp) {
            nextp = VN_AS(argp->nextp(), Arg);
            if (const AstConst* const constp = VN_CAST(argp->exprp(), Const)) {
                UASSERT_OBJ(constp->num().isNull(), constp,
                            "Non-null AstConst arg to randomize() should have been "
                            "rejected by V3Width");
                hasNullArg = true;
                VL_DO_DANGLING(argp->unlinkFrBack()->deleteTree(), argp);
            }
        }
        // This assumes arguments to always be a member sel from nodep->fromp(), if applicable
        // e.g. LinkDot transformed a.randomize(b, a.c) -> a.randomize(a.b, a.c)
        // Merge pins with common prefixes so that setting their rand mode doesn't interfere
        // with each other.
        // e.g. a.randomize(a.b, a.c, a.b.d) -> a.randomize(a.b, a.c)
        for (AstArg *argp = nodep->argsp(), *nextp = nullptr; argp; argp = nextp) {
            nextp = VN_AS(argp->nextp(), Arg);
            for (AstArg *otherArgp = nextp, *otherNextp = nullptr; otherArgp;
                 otherArgp = otherNextp) {
                otherNextp = VN_AS(otherArgp->nextp(), Arg);
                if (AstNodeExpr* const prefixp
                    = sliceToCommonPrefix(argp->exprp(), otherArgp->exprp())) {
                    if (prefixp == argp->exprp()) {
                        if (nextp == otherArgp) nextp = VN_AS(nextp->nextp(), Arg);
                        VL_DO_DANGLING(otherArgp->unlinkFrBack()->deleteTree(), otherArgp);
                        continue;
                    }
                }
                if (AstNodeExpr* const prefixp
                    = sliceToCommonPrefix(otherArgp->exprp(), argp->exprp())) {
                    if (prefixp == otherArgp->exprp()) {
                        VL_DO_DANGLING(argp->unlinkFrBack()->deleteTree(), argp);
                        break;
                    }
                }
            }
        }
        // Construct temp vars, and store and restore statements
        std::set<AstVar*> savedRandModeVarps;
        AstVar* tmpVarps = nullptr;
        AstNode* storeStmtsp = nullptr;
        AstNode* setStmtsp = nullptr;
        AstNodeStmt* restoreStmtsp = nullptr;
        const auto saveMode = [&](AstNodeExpr* const exprp, AstVar* const modeVarp) {
            if (!modeVarp || !savedRandModeVarps.emplace(modeVarp).second) return;
            AstVar* const tmpp = makeTmpRandModeVar(exprp, modeVarp, storeStmtsp, restoreStmtsp);
            tmpVarps = AstNode::addNext(tmpVarps, tmpp);
        };
        if (nodep->argsp()) {
            const AstMethodCall* const methodp = VN_CAST(nodep, MethodCall);
            AstClass* const targetp
                = methodp ? VN_AS(methodp->fromp()->dtypep()->skipRefp(), ClassRefDType)->classp()
                          : VN_AS(m_modp, Class);
            AstVar* const instanceModep = getRandModeVarFromClass(targetp);
            AstVar* const staticModep = getStaticRandModeVar(targetp);
            AstVar* const anchorVarp = instanceModep ? instanceModep : staticModep;
            if (anchorVarp) {
                FileLine* const fl = nodep->fileline();
                AstNodeExpr* const anchorp
                    = methodp ? static_cast<AstNodeExpr*>(new AstMemberSel{
                                    fl, methodp->fromp()->cloneTree(false), anchorVarp})
                              : new AstVarRef{fl, VN_AS(anchorVarp->user2p(), NodeModule),
                                              anchorVarp, VAccess::READ};
                // The selected list excludes every other instance and static rand variable.
                // Save both arrays before enabling any selected slots, then restore both.
                saveMode(anchorp, instanceModep);
                saveMode(anchorp, staticModep);
                VL_DO_DANGLING(pushDeletep(anchorp), anchorp);
            }
        }
        for (AstArg *argp = nodep->argsp(), *nextp = nullptr; argp; argp = nextp) {
            nextp = VN_AS(argp->nextp(), Arg);
            AstNodeExpr* exprp = argp->exprp();
            AstNodeExpr* const commonPrefixp = sliceToCommonPrefix(exprp, nodep);
            UASSERT_OBJ(commonPrefixp != exprp, nodep,
                        "Common prefix should be different than pin");
            FileLine* const fl = argp->fileline();
            while (exprp) {
                if (commonPrefixp == exprp) break;
                AstVar* const randVarp = getVarFromRef(exprp);
                AstClass* const classp = VN_AS(randVarp->user2p(), Class);
                AstVar* const randModeVarp = randVarp->lifetime().isStatic()
                                                 ? getStaticRandModeVar(classp)
                                                 : getRandModeVarFromClass(classp);
                UASSERT_OBJ(randModeVarp, randVarp,
                            "Rand var with rand_mode must have a mode array");
                saveMode(exprp, randModeVarp);
                saveMode(exprp, getStaticRandModeVar(classp));
                const RandomizeMode randMode = {.asInt = randVarp->user1()};
                AstCMethodHard* setp = new AstCMethodHard{
                    fl, makeModeVarRef(exprp, randModeVarp, VAccess::WRITE),
                    VCMethod::ARRAY_AT_WRITE, new AstConst{fl, randMode.index}};
                setp->dtypeSetUInt32();
                setStmtsp
                    = AstNode::addNext(setStmtsp, new AstAssign{fl, setp, new AstConst{fl, 1}});
                exprp = getFromp(exprp);
            }
            argp->unlinkFrBack()->deleteTree();
        }
        if (hasNullArg) {  // Re-point to the per-class __Vrandomize_null wrapper
            AstClass* targetClassp = nullptr;
            AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall);
            if (methodCallp) {
                const AstNodeDType* const fromDTypep = methodCallp->fromp()->dtypep();
                const AstClassRefDType* const crdtp
                    = VN_CAST(fromDTypep->skipRefp(), ClassRefDType);
                UASSERT_OBJ(crdtp, nodep, "randomize(null) receiver is not a class type");
                targetClassp = crdtp->classp();
            } else {
                targetClassp = VN_CAST(m_modp, Class);
            }
            UASSERT_OBJ(targetClassp, nodep, "randomize(null) target class unresolved");
            AstFunc* const checkOnlyFuncp = getCreateRandomizeNullFunc(targetClassp);
            nodep->name(checkOnlyFuncp->name());
            nodep->taskp(checkOnlyFuncp);
            nodep->dtypeFrom(checkOnlyFuncp->dtypep());
        }
        if (tmpVarps) {
            UASSERT_OBJ(storeStmtsp && setStmtsp && restoreStmtsp, nodep, "Should have stmts");
            VNRelinker relinker;
            m_stmtp->unlinkFrBack(&relinker);
            AstNode* const stmtsp = tmpVarps;
            stmtsp->addNext(storeStmtsp);
            stmtsp->addNext(setStmtsp);
            stmtsp->addNext(m_stmtp);
            stmtsp->addNext(restoreStmtsp);
            relinker.relink(new AstBegin{nodep->fileline(), "", stmtsp, true});
        }
    }

    // Create a class method `__Vrandomize_null` that implements the IEEE
    // 1800-2023 18.11 semantic: validate all declared constraints against the
    // current runtime values without assigning new ones. Body is:
    //   1. pre_randomize() -- always (IEEE 1800-2023 18.6.2; 18.11 has no
    //      carve-out for the null case).
    //   2. Compute result:
    //      - no constraints: `fvar = 1` (trivially satisfied; IEEE 18.11.1).
    //      - has constraints: clear solver constraints, re-run
    //        `__Vsetup_constraints`, then `fvar = gen.next_check_only(rng)`.
    //   3. if (fvar) post_randomize() -- IEEE 1800-2023 18.6.3 says
    //      post_randomize is not called when randomize() fails.
    AstFunc* getCreateRandomizeNullFunc(AstClass* const classp) {
        static const char* const name = "__Vrandomize_null";
        if (AstFunc* const existingp = VN_AS(m_memberMap.findMember(classp, name), Func)) {
            return existingp;
        }
        FileLine* const fl = classp->fileline();
        AstFunc* const funcp = V3Randomize::newRandomizeFunc(m_memberMap, classp, name);
        AstVar* const fvarp = VN_AS(funcp->fvarp(), Var);

        // 1. pre_randomize -- always
        addPrePostCall(classp, funcp, "pre_randomize");

        // 2. Compute result
        AstVar* const classGenp = getRandomGenerator(classp);
        if (!classGenp) {
            funcp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, fvarp, VAccess::WRITE},
                                           new AstConst{fl, AstConst::WidthedValue{}, 32, 1}});
        } else {
            AstNodeModule* const genModp = VN_AS(classGenp->user2p(), NodeModule);
            funcp->addStmtsp(implementConstraintsClear(fl, classGenp));
            AstTask* const setupAllTaskp = getCreateConstraintSetupFunc(classp);
            funcp->addStmtsp((new AstTaskRef{fl, setupAllTaskp})->makeStmt());
            AstCExpr* const solverCallp = new AstCExpr{fl};
            solverCallp->dtypeSetBit();
            solverCallp->add(new AstVarRef{fl, genModp, classGenp, VAccess::READWRITE});
            solverCallp->add(".next_check_only(__Vm_rng)");
            funcp->addStmtsp(
                new AstAssign{fl, new AstVarRef{fl, fvarp, VAccess::WRITE}, solverCallp});
            classp->needRNG(true);
        }

        // 3. post_randomize -- only if result is non-zero
        if (AstTask* const userPostp = findPrePostTask(classp, "post_randomize")) {
            AstTaskRef* const callp = new AstTaskRef{userPostp->fileline(), userPostp};
            funcp->addStmtsp(
                new AstIf{fl, new AstVarRef{fl, fvarp, VAccess::READ}, callp->makeStmt()});
        }

        return funcp;
    }

    // Rewrite a LogIf-of-Dist chain into nested AstConstraintIf. The outermost
    // AstLogIf shell is left for the caller's AstConstraintExpr to free; inner
    // shells are deleted here once their children are transplanted.
    AstConstraintIf* liftLogIfChainToConstraintIf(AstLogIf* logIfp) {
        FileLine* const fl = logIfp->fileline();
        AstNodeExpr* const condp = logIfp->lhsp()->unlinkFrBack();
        AstNodeExpr* const rhsp = logIfp->rhsp()->unlinkFrBack();
        AstNode* thenBodyp;
        if (AstLogIf* const innerLogIfp = VN_CAST(rhsp, LogIf)) {
            thenBodyp = liftLogIfChainToConstraintIf(innerLogIfp);
            VL_DO_DANGLING(pushDeletep(innerLogIfp), innerLogIfp);
        } else {
            thenBodyp = new AstConstraintExpr{fl, rhsp};
        }
        return new AstConstraintIf{fl, condp, thenBodyp, nullptr};
    }

    static bool distBoundRefsRandVar(const AstNode* boundp) {
        return boundp->exists(
            [](const AstVarRef* vrefp) { return vrefp->varp()->rand().isRandomizable(); });
    }

    static bool distBoundRefsModeVar(const AstNode* boundp) {
        return boundp->exists([](const AstVarRef* vrefp) {
            if (!vrefp->varp()->rand().isRandomizable()) return false;
            const RandomizeMode rmode = {.asInt = vrefp->varp()->user1()};
            return rmode.usesMode;
        });
    }

    // (distExpr >= lo) && (distExpr <= hi); signed comparisons for signed vars
    static AstNodeExpr* newDistRangeMembership(AstDist* distp, const AstInsideRange* irp) {
        FileLine* const fl = distp->fileline();
        const bool isSigned = distp->exprp()->isSigned();
        AstNodeExpr* const distExprGtep = distp->exprp()->cloneTreePure(false);
        AstNodeExpr* const distExprLtep = distp->exprp()->cloneTreePure(false);
        distExprGtep->user1(true);
        distExprLtep->user1(true);
        AstNodeExpr* const gep
            = isSigned ? static_cast<AstNodeExpr*>(
                             new AstGteS{fl, distExprGtep, irp->lhsp()->cloneTreePure(false)})
                       : static_cast<AstNodeExpr*>(
                             new AstGte{fl, distExprGtep, irp->lhsp()->cloneTreePure(false)});
        AstNodeExpr* const lep
            = isSigned ? static_cast<AstNodeExpr*>(
                             new AstLteS{fl, distExprLtep, irp->rhsp()->cloneTreePure(false)})
                       : static_cast<AstNodeExpr*>(
                             new AstLte{fl, distExprLtep, irp->rhsp()->cloneTreePure(false)});
        gep->user1(true);
        lep->user1(true);
        AstNodeExpr* const andp = new AstLogAnd{fl, gep, lep};
        andp->user1(true);
        return andp;
    }

    struct DistBucket final {
        AstNodeExpr* rangep;  // A single value or an InsideRange
        AstNodeExpr* weightExprp;  // Effective 64-bit weight (range weight scaled by size)
    };

    // Non-zero-weight buckets with each weight extended to 64 bits.
    std::vector<DistBucket> collectDistBuckets(AstDist* const distp) {
        FileLine* const fl = distp->fileline();
        std::vector<DistBucket> buckets;
        for (AstDistItem* ditemp = distp->itemsp(); ditemp;
             ditemp = VN_AS(ditemp->nextp(), DistItem)) {
            if (const AstConst* const constp = VN_CAST(ditemp->weightp(), Const)) {
                if (constp->toUQuad() == 0) continue;
            }
            AstNodeExpr* weightExprp
                = new AstExtend{fl, ditemp->weightp()->cloneTreePure(false), 64};
            // := on a range weights every element, so scale by the range size.
            if (!ditemp->isWhole()) {
                if (const AstInsideRange* const irp = VN_CAST(ditemp->rangep(), InsideRange)) {
                    const AstConst* const lop = VN_CAST(irp->lhsp(), Const);
                    const AstConst* const hip = VN_CAST(irp->rhsp(), Const);
                    AstNodeExpr* rangeSizep;
                    if (lop && hip) {
                        const uint64_t rangeSize = hip->toUQuad() - lop->toUQuad() + 1;
                        rangeSizep = new AstConst{fl, AstConst::Unsized64{}, rangeSize};
                    } else {
                        rangeSizep = new AstAdd{
                            fl, new AstConst{fl, AstConst::Unsized64{}, 1},
                            new AstSub{fl,
                                       new AstExtend{fl, irp->rhsp()->cloneTreePure(false), 64},
                                       new AstExtend{fl, irp->lhsp()->cloneTreePure(false), 64}}};
                    }
                    weightExprp = new AstMul{fl, weightExprp, rangeSizep};
                }
            }
            buckets.push_back({ditemp->rangep(), weightExprp});
        }
        return buckets;
    }

    // Membership test for one bucket: a range comparison or an equality.
    static AstNodeExpr* newDistMembershipTerm(AstDist* distp, AstNodeExpr* rangep) {
        if (const AstInsideRange* const irp = VN_CAST(rangep, InsideRange)) {
            return newDistRangeMembership(distp, irp);
        }
        FileLine* const fl = distp->fileline();
        AstNodeExpr* const eqExprp = distp->exprp()->cloneTreePure(false);
        eqExprp->user1(true);
        AstNodeExpr* const eqp = new AstEq{fl, eqExprp, rangep->cloneTreePure(false)};
        eqp->user1(true);
        return eqp;
    }

    // Hard constraint that the dist value stays inside the union of its ranges
    // (IEEE 1800-2023 18.5.3: values outside the set must never appear).
    AstConstraintExpr* buildDistMembership(AstDist* distp,
                                           const std::vector<DistBucket>& buckets) {
        FileLine* const fl = distp->fileline();
        AstNodeExpr* unionExprp = nullptr;
        for (const auto& bucket : buckets) {
            AstNodeExpr* const memberp = newDistMembershipTerm(distp, bucket.rangep);
            if (!unionExprp) {
                unionExprp = memberp;
            } else {
                unionExprp = new AstLogOr{fl, memberp, unionExprp};
                unionExprp->user1(true);
            }
        }
        return new AstConstraintExpr{fl, unionExprp};
    }

    // Gate junction with constants folded and identical terms merged.
    AstNodeExpr* newGateJoin(FileLine* fl, AstNodeExpr* ap, AstNodeExpr* bp, bool isAnd) {
        if (ap->sameTree(bp)) {
            VL_DO_DANGLING(pushDeletep(bp), bp);
            return ap;
        }
        if (VN_IS(bp, Const)) std::swap(ap, bp);
        if (VN_IS(ap, Const)) {
            const bool constWins = VN_AS(ap, Const)->isZero() == isAnd;
            if (!constWins) std::swap(ap, bp);
            VL_DO_DANGLING(pushDeletep(bp), bp);
            return ap;
        }
        if (isAnd) return new AstLogAnd{fl, ap, bp};
        return new AstLogOr{fl, ap, bp};
    }
    AstNodeExpr* newGateOr(FileLine* fl, AstNodeExpr* ap, AstNodeExpr* bp) {
        return newGateJoin(fl, ap, bp, false);
    }
    AstNodeExpr* newGateAnd(FileLine* fl, AstNodeExpr* ap, AstNodeExpr* bp) {
        return newGateJoin(fl, ap, bp, true);
    }

    // The rand_mode bit of varp: static class var, owner object's array via the
    // member select, or this object's array.
    AstNodeExpr* newModeBitRead(AstVar* varp, const AstMemberSel* mselp, AstVar* randModeVarp,
                                FileLine* fl) {
        AstNodeExpr* arrayp = nullptr;
        if (varp->lifetime().isStatic()) {
            AstClass* const ownerp = VN_CAST(varp->user2p(), Class);
            UASSERT_OBJ(ownerp, varp, "usesMode static var without an owning class");
            AstVar* const smodep = getStaticRandModeVar(ownerp);
            UASSERT_OBJ(smodep, varp, "usesMode static var without a static rand-mode array");
            arrayp = new AstVarRef{fl, VN_AS(smodep->user2p(), NodeModule), smodep, VAccess::READ};
        } else if (mselp) {
            AstVar* const memberModep = getRandModeVarFromClass(VN_AS(varp->user2p(), NodeModule));
            UASSERT_OBJ(memberModep, varp, "usesMode member without a class rand-mode array");
            arrayp = new AstMemberSel{fl, mselp->fromp()->cloneTreePure(false), memberModep};
        } else {
            UASSERT_OBJ(randModeVarp, varp, "rand_mode variable without a class mode array");
            arrayp = new AstVarRef{fl, VN_AS(randModeVarp->user2p(), NodeModule), randModeVarp,
                                   VAccess::READ};
        }
        const RandomizeMode rmode = {.asInt = varp->user1()};
        AstCMethodHard* const atp
            = new AstCMethodHard{fl, arrayp, VCMethod::ARRAY_AT, new AstConst{fl, rmode.index}};
        atp->dtypeSetUInt32();
        return atp;
    }

    // The rand_mode bit of one variable access, or a constant when it has none.
    // A non-rand value can never be re-drawn; a non-rand owner level is skipped.
    AstNodeExpr* newVarGate(AstVar* varp, const AstMemberSel* mselp, bool ownerLevel,
                            AstVar* randModeVarp, FileLine* fl) {
        if (!varp->rand().isRandomizable()) {
            return new AstConst{fl, AstConst::BitTrue{}, ownerLevel};
        }
        const RandomizeMode rmode = {.asInt = varp->user1()};
        if (!rmode.usesMode) return new AstConst{fl, AstConst::BitTrue{}};
        return newModeBitRead(varp, mselp, randModeVarp, fl);
    }

    // Change bit of one variable access, ANDed level by level down the
    // member-select owner path.
    AstNodeExpr* newAccessGate(const AstNode* nodep, bool ownerLevel, AstVar* randModeVarp,
                               FileLine* fl) {
        if (const AstMemberSel* const mselp = VN_CAST(nodep, MemberSel)) {
            return newGateAnd(fl, newVarGate(mselp->varp(), mselp, ownerLevel, randModeVarp, fl),
                              newAccessGate(mselp->fromp(), true, randModeVarp, fl));
        }
        if (const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef)) {
            return newVarGate(refp->varp(), nullptr, ownerLevel, randModeVarp, fl);
        }
        if (const AstNodeSel* const selp = VN_CAST(nodep, NodeSel)) {
            return newAccessGate(selp->fromp(), true, randModeVarp, fl);
        }
        if (distBoundRefsModeVar(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: 'rand_mode' on a variable used inside this form of"
                          " 'dist' expression");
        }
        return new AstConst{fl, AstConst::BitTrue{}};
    }

    // Gate of one dist expression node: nonzero while its value can still be
    // freshly drawn. Constant when no runtime rand_mode bit is involved.
    AstNodeExpr* newDistGate(const AstNode* nodep, AstVar* randModeVarp, FileLine* fl) {
        if (VN_IS(nodep, NodeVarRef) || VN_IS(nodep, MemberSel)) {
            return newAccessGate(nodep, false, randModeVarp, fl);
        }
        // Dynamic-array and queue element reads are lowered to ARRAY_AT before this pass.
        // As with an AstNodeSel, the selected value is redrawn through its owning aggregate;
        // the index expression does not itself control whether that value is randomized.
        if (const AstCMethodHard* const methodp = VN_CAST(nodep, CMethodHard)) {
            if (methodp->method() == VCMethod::ARRAY_AT) {
                return newDistGate(methodp->fromp(), randModeVarp, fl);
            }
        }
        // A selection is drawn through its base; the index never gates.
        if (const AstNodeSel* const selp = VN_CAST(nodep, NodeSel)) {
            return newDistGate(selp->fromp(), randModeVarp, fl);
        }
        if (const AstSel* const selp = VN_CAST(nodep, Sel)) {
            return newDistGate(selp->fromp(), randModeVarp, fl);
        }
        // A conditional re-draws through an active selector or the selected arm.
        if (const AstCond* const condp = VN_CAST(nodep, Cond)) {
            AstNodeExpr* const thenGatep = newDistGate(condp->thenp(), randModeVarp, fl);
            AstNodeExpr* elseGatep = newDistGate(condp->elsep(), randModeVarp, fl);
            AstNodeExpr* armGatep = thenGatep;
            if (thenGatep->sameTree(elseGatep)) {
                VL_DO_DANGLING(pushDeletep(elseGatep), elseGatep);
            } else {
                armGatep
                    = new AstCond{fl, condp->condp()->cloneTreePure(false), thenGatep, elseGatep};
            }
            return newGateOr(fl, newDistGate(condp->condp(), randModeVarp, fl), armGatep);
        }
        if (const AstNodeUniop* const uopp = VN_CAST(nodep, NodeUniop)) {
            return newDistGate(uopp->lhsp(), randModeVarp, fl);
        }
        if (const AstNodeBiop* const bopp = VN_CAST(nodep, NodeBiop)) {
            return newGateOr(fl, newDistGate(bopp->lhsp(), randModeVarp, fl),
                             newDistGate(bopp->rhsp(), randModeVarp, fl));
        }
        if (distBoundRefsModeVar(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: 'rand_mode' on a variable used inside this form of"
                          " 'dist' expression");
        }
        // Constants and remaining forms re-draw only if a rand var is inside.
        return new AstConst{fl, AstConst::BitTrue{}, distBoundRefsRandVar(nodep)};
    }

    // Membership union of the dist set, with runtime-zero weights excluded.
    AstConstraintExpr* buildFrozenMembership(AstDist* distp,
                                             const std::vector<DistBucket>& buckets) {
        FileLine* const fl = distp->fileline();
        AstNodeExpr* unionExprp = nullptr;
        for (const auto& bucket : buckets) {
            AstNodeExpr* termp = newDistMembershipTerm(distp, bucket.rangep);
            // A weight that is zero only at runtime excludes the bucket's values too.
            const bool runtimeWeight
                = bucket.weightExprp->exists([](const AstNodeVarRef*) { return true; });
            if (runtimeWeight) {
                AstNeq* const nzp = new AstNeq{fl, bucket.weightExprp->cloneTreePure(false),
                                               new AstConst{fl, AstConst::Unsized64{}, 0}};
                nzp->user1(true);
                termp = new AstLogAnd{fl, termp, nzp};
                termp->user1(true);
            }
            if (unionExprp) {
                unionExprp = new AstLogOr{fl, unionExprp, termp};
                unionExprp->user1(true);
            } else {
                unionExprp = termp;
            }
        }
        return new AstConstraintExpr{fl, unionExprp};
    }

    // Weighted chain while the dist value can still be freshly drawn, membership
    // once it is frozen; membership only when it can never be re-drawn.
    AstNode* gateFrozenDist(AstNode* chainp, AstDist* distp,
                            const std::vector<DistBucket>& buckets, AstVar* randModeVarp) {
        FileLine* const fl = distp->fileline();
        AstNodeExpr* gatep = newDistGate(distp->exprp(), randModeVarp, fl);
        if (VN_IS(gatep, Const)) {
            const bool drawable = !VN_AS(gatep, Const)->isZero();
            VL_DO_DANGLING(pushDeletep(gatep), gatep);
            if (drawable) return chainp;
            VL_DO_DANGLING(pushDeletep(chainp), chainp);
            return buildFrozenMembership(distp, buckets);
        }
        return new AstConstraintIf{fl, gatep, chainp, buildFrozenMembership(distp, buckets)};
    }

    AstNodeExpr* newUniformRangePick(AstDist* distp, const AstInsideRange* irp) {
        FileLine* const fl = distp->fileline();
        AstNodeExpr* const distExprCopyp = distp->exprp()->cloneTreePure(false);
        distExprCopyp->user1(true);
        const int distWidth = distp->exprp()->width();
        const AstConst* const lopC = VN_CAST(irp->lhsp(), Const);
        const AstConst* const hipC = VN_CAST(irp->rhsp(), Const);
        AstNodeExpr* rangeSzp;
        if (lopC && hipC) {
            const uint64_t rsz = hipC->toUQuad() - lopC->toUQuad() + 1;
            rangeSzp = new AstConst{fl, AstConst::Unsized64{}, rsz};
        } else {
            const bool isSigned = irp->lhsp()->isSigned();
            AstNodeExpr* const lo64p
                = isSigned ? static_cast<AstNodeExpr*>(
                                 new AstExtendS{fl, irp->lhsp()->cloneTreePure(false), 64})
                           : static_cast<AstNodeExpr*>(
                                 new AstExtend{fl, irp->lhsp()->cloneTreePure(false), 64});
            AstNodeExpr* const hi64p
                = isSigned ? static_cast<AstNodeExpr*>(
                                 new AstExtendS{fl, irp->rhsp()->cloneTreePure(false), 64})
                           : static_cast<AstNodeExpr*>(
                                 new AstExtend{fl, irp->rhsp()->cloneTreePure(false), 64});
            rangeSzp = new AstAdd{fl, new AstConst{fl, AstConst::Unsized64{}, 1ULL},
                                  new AstSub{fl, hi64p, lo64p}};
        }
        AstNodeExpr* const rand64p = new AstRand{fl, nullptr, false};
        rand64p->dtypeSetUInt64();
        AstNodeExpr* const offsetp
            = new AstCCast{fl, new AstModDiv{fl, rand64p, rangeSzp}, distWidth};
        AstNodeExpr* const valuep = new AstAdd{fl, irp->lhsp()->cloneTreePure(false), offsetp};
        AstNodeExpr* const eqp = new AstEq{fl, distExprCopyp, valuep};
        eqp->user1(true);
        return eqp;
    }

    // Soft weighted bucket chain: select a bucket by bucketVar against cumulative weights.
    AstNode* buildWeightedBucketChain(AstDist* distp, const std::vector<DistBucket>& buckets,
                                      AstVar* bucketVarp,
                                      const std::vector<AstNodeExpr*>& cumSums) {
        FileLine* const fl = distp->fileline();
        AstNode* chainp = nullptr;
        for (int i = static_cast<int>(buckets.size()) - 1; i >= 0; --i) {
            AstNodeExpr* constraintExprp;
            const AstInsideRange* const irp = VN_CAST(buckets[i].rangep, InsideRange);
            if (irp && (distBoundRefsRandVar(irp->lhsp()) || distBoundRefsRandVar(irp->rhsp()))) {
                constraintExprp = newDistRangeMembership(distp, irp);
            } else if (irp) {
                constraintExprp = newUniformRangePick(distp, irp);
            } else {
                AstNodeExpr* const distExprCopyp = distp->exprp()->cloneTreePure(false);
                distExprCopyp->user1(true);
                constraintExprp
                    = new AstEq{fl, distExprCopyp, buckets[i].rangep->cloneTreePure(false)};
                constraintExprp->user1(true);
            }
            AstConstraintExpr* const thenp = new AstConstraintExpr{fl, constraintExprp};
            thenp->isSoft(true);
            if (!chainp) {
                chainp = thenp;
            } else {
                AstNodeExpr* const condp
                    = new AstLte{fl, new AstVarRef{fl, bucketVarp, VAccess::READ}, cumSums[i]};
                chainp = new AstConstraintIf{fl, condp, thenp, chainp};
            }
        }
        return chainp;
    }

    // Replace AstDist with weighted bucket selection via AstConstraintIf chain.
    // Supports both constant and variable weight expressions.
    void lowerDistConstraints(AstTask* taskp, AstNode* constrItemsp, AstVar* randModeVarp,
                              AstConstraintForeach* foreachp = nullptr) {
        // When inside a foreach, bucket preamble stmts are stored in foreachp->user3p()
        // (as a linked list) so visit(AstConstraintForeach*) can inject them into the
        // real AstForeach body. Outside a foreach, they go directly into taskp.
        AstNode* foreachTailp = nullptr;
        auto addStmt = [&](AstNode* nodep) {
            if (foreachp) {
                if (!foreachTailp) {
                    foreachp->user3p(nodep);
                    foreachTailp = nodep;
                } else {
                    foreachTailp->addNext(nodep);
                    foreachTailp = nodep;
                }
            } else {
                taskp->addStmtsp(nodep);
            }
        };

        for (AstNode *nextip, *itemp = constrItemsp; itemp; itemp = nextip) {
            nextip = itemp->nextp();

            // dist can appear inside an if/else or foreach constraint.
            if (AstConstraintIf* const cifp = VN_CAST(itemp, ConstraintIf)) {
                UASSERT_OBJ(cifp->thensp(), cifp, "constraint if without a then body");
                lowerDistConstraints(taskp, cifp->thensp(), randModeVarp, foreachp);
                if (cifp->elsesp()) {
                    lowerDistConstraints(taskp, cifp->elsesp(), randModeVarp, foreachp);
                }
                continue;
            }
            if (AstConstraintForeach* const cfep = VN_CAST(itemp, ConstraintForeach)) {
                UASSERT_OBJ(cfep->bodyp(), cfep, "constraint foreach without a body");
                lowerDistConstraints(taskp, cfep->bodyp(), randModeVarp, cfep);
                continue;
            }

            AstConstraintExpr* const constrExprp = VN_CAST(itemp, ConstraintExpr);
            if (!constrExprp) continue;

            // `cond -> x dist {...}` parses as ConstraintExpr(LogIf(cond, Dist)).
            // This pass only scans ConstraintExpr/If/Foreach for Dist, so lift the
            // LogIf chain into nested ConstraintIf first. Chains like
            // `a -> b -> dist` nest accordingly.
            if (AstLogIf* const topLogIfp = VN_CAST(constrExprp->exprp(), LogIf)) {
                AstNode* chainEndp = topLogIfp->rhsp();
                while (AstLogIf* const innerp = VN_CAST(chainEndp, LogIf)) {
                    chainEndp = innerp->rhsp();
                }
                if (VN_IS(chainEndp, Dist)) {
                    AstConstraintIf* const liftedp = liftLogIfChainToConstraintIf(topLogIfp);
                    constrExprp->replaceWith(liftedp);
                    VL_DO_DANGLING(pushDeletep(constrExprp), constrExprp);
                    lowerDistConstraints(taskp, liftedp->thensp(), randModeVarp, foreachp);
                    continue;
                }
            }

            AstDist* const distp = VN_CAST(constrExprp->exprp(), Dist);
            if (!distp) continue;

            FileLine* const fl = distp->fileline();

            std::vector<DistBucket> buckets = collectDistBuckets(distp);

            if (buckets.empty()) {
                // All weights are zero: dist is vacuously true (unconstrained)
                AstConstraintExpr* const truep
                    = new AstConstraintExpr{fl, new AstConst{fl, AstConst::BitTrue{}}};
                constrExprp->replaceWith(truep);
                VL_DO_DANGLING(pushDeletep(constrExprp), constrExprp);
                continue;
            }

            AstConstraintExpr* const membershipp = buildDistMembership(distp, buckets);

            // Build totalWeight expression: w[0] + w[1] + ... + w[N-1]
            AstNodeExpr* totalWeightExprp = nullptr;
            for (auto& bucket : buckets) {
                if (!totalWeightExprp) {
                    totalWeightExprp = bucket.weightExprp->cloneTreePure(false);
                } else {
                    totalWeightExprp = new AstAdd{fl, totalWeightExprp,
                                                  bucket.weightExprp->cloneTreePure(false)};
                    totalWeightExprp->dtypeSetUInt64();
                }
            }

            // Store totalWeight in temp var (evaluated once, used twice)
            const int distId = m_distNum++;
            const std::string totalName = "__Vdist_total" + cvtToStr(distId);
            AstVar* const totalVarp
                = new AstVar{fl, VVarType::BLOCKTEMP, totalName, taskp->findUInt64DType()};
            totalVarp->noSubst(true);
            totalVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            totalVarp->funcLocal(true);
            totalVarp->isInternal(true);
            addStmt(totalVarp);
            addStmt(
                new AstAssign{fl, new AstVarRef{fl, totalVarp, VAccess::WRITE}, totalWeightExprp});

            // bucketVar = (rand64() % totalWeight) + 1
            const std::string bucketName = "__Vdist_bucket" + cvtToStr(distId);
            AstVar* const bucketVarp
                = new AstVar{fl, VVarType::BLOCKTEMP, bucketName, taskp->findUInt64DType()};
            bucketVarp->noSubst(true);
            bucketVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bucketVarp->funcLocal(true);
            bucketVarp->isInternal(true);
            addStmt(bucketVarp);

            AstNodeExpr* const randp = new AstRand{fl, nullptr, false};
            randp->dtypeSetUInt64();
            addStmt(new AstAssign{
                fl, new AstVarRef{fl, bucketVarp, VAccess::WRITE},
                new AstAdd{
                    fl, new AstConst{fl, AstConst::Unsized64{}, 1},
                    new AstModDiv{fl, randp, new AstVarRef{fl, totalVarp, VAccess::READ}}}});

            // Build cumulative sum expressions forward: cumSum[i] = w[0]+...+w[i]
            std::vector<AstNodeExpr*> cumSums;
            AstNodeExpr* runningSump = nullptr;
            for (size_t i = 0; i < buckets.size(); ++i) {
                if (!runningSump) {
                    runningSump = buckets[i].weightExprp->cloneTreePure(false);
                } else {
                    runningSump = new AstAdd{fl, runningSump,
                                             buckets[i].weightExprp->cloneTreePure(false)};
                    runningSump->dtypeSetUInt64();
                }
                cumSums.push_back(runningSump->cloneTreePure(true));
            }

            AstNode* chainp = buildWeightedBucketChain(distp, buckets, bucketVarp, cumSums);

            chainp = gateFrozenDist(chainp, distp, buckets, randModeVarp);

            constrExprp->replaceWith(chainp);
            VL_DO_DANGLING(pushDeletep(constrExprp), constrExprp);
            // Hard membership precedes the soft bucket chain in the constraint list.
            chainp->addHereThisAsNext(membershipp);

            // Clean up nodes used only as clone templates (never inserted into tree)
            for (auto& bucket : buckets) {
                VL_DO_DANGLING(pushDeletep(bucket.weightExprp), bucket.weightExprp);
            }
            VL_DO_DANGLING(pushDeletep(runningSump), runningSump);
            // Last cumSum is unused (last bucket is unconditional default)
            pushDeletep(cumSums.back());
        }
    }

    static bool isDynArrOfClassTypeRecurse(const AstNodeDType* const dtypep) {
        const AstNodeDType* const refp = dtypep->skipRefp();
        if (VN_IS(refp, DynArrayDType) || VN_IS(refp, QueueDType)) {
            return isDynArrOfClassTypeRecurse(refp->subDTypep());
        } else if (VN_IS(refp, ClassRefDType)) {
            return true;
        }
        return false;
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        VL_RESTORER(m_randCaseNum);
        VL_RESTORER_COPY(m_libraryModeUniqueNames);
        VL_RESTORER_COPY(m_libraryInlineUniqueNames);
        VL_RESTORER_COPY(m_receiverUniqueNames);
        m_modp = nodep;
        m_randCaseNum = 0;
        m_libraryModeUniqueNames.reset();
        m_libraryInlineUniqueNames.reset();
        m_receiverUniqueNames.reset();
        iterateChildren(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstClass* nodep) override {
        if (!m_processedClasses.emplace(nodep).second) return;
        // A derived class consumes inherited constraint bodies when creating its setup tasks.
        // Prepare base-class array sizes first, even when the base is declared later.
        if (nodep->extendsp()) iterate(nodep->extendsp()->classp());
        VL_RESTORER(m_modp);
        VL_RESTORER(m_randCaseNum);
        VL_RESTORER(m_distNum);
        VL_RESTORER_COPY(m_libraryModeUniqueNames);
        VL_RESTORER_COPY(m_libraryInlineUniqueNames);
        VL_RESTORER_COPY(m_receiverUniqueNames);
        m_modp = nodep;
        m_randCaseNum = 0;
        m_distNum = 0;
        m_libraryModeUniqueNames.reset();
        m_libraryInlineUniqueNames.reset();
        m_receiverUniqueNames.reset();
        m_writtenVars.clear();  // Each class has its own set of written variables

        // Future consumers may add callbacks on derived classes. Keep the library's slots and
        // inline-randomize dispatch fixed before those consumers exist. Bases are processed
        // first, so descendants inherit the requirement without scanning the whole hierarchy.
        const bool libraryCallbacks = v3Global.opt.outputGroupsLibrary() > 0
                                      && !nodep->isInterfaceClass()
                                      && EmitCUtil::modInLibrary(nodep);
        if (libraryCallbacks) {
            // Width may already have declared randomize() for an explicit consumer call.
            // Create the same placeholder for implicitly randomized library classes before
            // adding callback wrappers, keeping function and coverage order independent.
            if (nodep->user1()) V3Randomize::newRandomizeFunc(m_memberMap, nodep);
            // External size constraints must not add fields to a precompiled class. Reserve
            // array size state without making an unconstrained array resize or enter a solve.
            nodep->foreachMember([&](AstClass* const ownerp, AstVar* const varp) {
                if (ownerp != nodep || !varp->rand().isRandomizable()) return;
                const AstNodeDType* const dtypep = varp->dtypep()->skipRefp();
                if (!VN_IS(dtypep, DynArrayDType) && !VN_IS(dtypep, QueueDType)) return;
                bool created = false;
                createOrGetSizeVar(nodep, varp, varp->fileline(), nodep->findIntDType(), created);
            });
        }
        if (libraryCallbacks
            || (nodep->extendsp() && m_stablePrePostClasses.count(nodep->extendsp()->classp()))) {
            m_stablePrePostClasses.emplace(nodep);
            getCreatePrePostCallback(nodep, "pre_randomize");
            getCreatePrePostCallback(nodep, "post_randomize");
        }

        iterateChildren(nodep);
        if (!nodep->user1()) return;  // Doesn't need randomize, or already processed
        UINFO(9, "Define randomize() for " << nodep);
        nodep->baseMostClassp()->needRNG(true);

        // Detect global-constraint ownership BEFORE the constraint items are
        // unlinked into setup tasks below (after that the member-selects are gone).
        const bool basicFirst = classOwnsGlobalConstraint(nodep);

        FileLine* fl = nodep->fileline();
        AstFunc* const randomizep = V3Randomize::newRandomizeFunc(m_memberMap, nodep);
        AstVar* const fvarp = VN_AS(randomizep->fvarp(), Var);
        AstVar* const randModeVarp = getRandModeVarFromClass(nodep);
        addPrePostCall(nodep, randomizep, "pre_randomize");

        // Call nested pre_randomize on rand class-type members (IEEE 18.4.1)
        if (classHasRandClassMembers(nodep)) {
            AstTask* const preTaskp = getCreateNestedCallbackTask(nodep, "pre");
            populateNestedCallbackTask(preTaskp, nodep, "pre_randomize");
            randomizep->addStmtsp((new AstTaskRef{fl, preTaskp})->makeStmt());
        }
        AstVar* const nestedp
            = new AstVar{fl, VVarType::VAR, "__Vnested", randomizep->findBitDType()};
        nestedp->direction(VDirection::INPUT);
        nestedp->funcLocal(true);
        nestedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        m_nestedRandomizeArgs.emplace(randomizep, nestedp);
        AstNode* const prep = randomizep->stmtsp();
        if (prep) prep->unlinkFrBackWithNext();
        randomizep->addStmtsp(nestedp);
        if (prep) {
            randomizep->addStmtsp(
                new AstIf{fl, new AstLogNot{fl, new AstVarRef{fl, nestedp, VAccess::READ}}, prep});
        }

        // Both IS_RANDOMIZED and IS_RANDOMIZED_GLOBAL classes need full constraint support
        // IS_RANDOMIZED_GLOBAL classes can be randomized independently
        AstNode* const afterPrep = randomizep->stmtsp() ? randomizep->stmtsp()->lastp() : nullptr;
        AstNodeExpr* beginValp = nullptr;
        AstVar* genp = getRandomGenerator(nodep);
        if (genp) {
            // Phase 1: Process all constraints (create tasks, run ConstraintExprVisitor)
            // Setup task refs are NOT added to setupAllTaskp here -- done in phase 2
            nodep->foreachMember([&](AstClass* const classp, AstConstraint* const constrp) {
                AstTask* taskp = VN_AS(constrp->user2p(), Task);
                if (!taskp) {
                    taskp = newSetupConstraintTask(classp, constrp->name());
                    constrp->user2p(taskp);
                }

                if (AstTask* const resizeTaskp = VN_CAST(constrp->user3p(), Task)) {
                    AstTask* const resizeAllTaskp = getCreateAggrResizeTask(nodep);
                    AstTaskRef* const resizeTaskRefp
                        = new AstTaskRef{constrp->fileline(), resizeTaskp};
                    resizeTaskRefp->classOrPackagep(classp);
                    resizeAllTaskp->addStmtsp(resizeTaskRefp->makeStmt());
                }

                if (constrp->itemsp()) expandUniqueElementList(constrp->itemsp());
                if (constrp->itemsp()) {
                    lowerDistConstraints(taskp, constrp->itemsp(), randModeVarp);
                }
                std::set<AstVar*>& sizeArrays = m_constraintSizeArrays[constrp];
                ConstraintExprVisitor{classp,        m_memberMap, constrp->itemsp(),
                                      nullptr,       genp,        randModeVarp,
                                      m_writtenVars, randomizep,  &sizeArrays};
                // An inherited task has already consumed its constraint AST.
                // Retain its size-phase requirements when reusing that task.
                m_sizeConstrainedArrays[nodep].insert(sizeArrays.begin(), sizeArrays.end());
                if (constrp->itemsp()) {
                    taskp->addStmtsp(wrapIfConstraintMode(
                        nodep, constrp, constrp->itemsp()->unlinkFrBackWithNext()));
                }
            });

            // Phase 2: Add setup task refs in depth order (deepest first = lowest priority)
            // Ensures outer-scope soft constraints override inner-scope (IEEE 18.5.13)
            {
                // Count nesting depth by GLOBAL_CONSTRAINT_SEPARATOR occurrences
                const auto constraintDepth = [](const AstConstraint* constrp) {
                    int depth = 0;
                    size_t pos = 0;
                    while ((pos = constrp->name().find(GLOBAL_CONSTRAINT_SEPARATOR, pos))
                           != std::string::npos) {
                        ++depth;
                        pos += std::strlen(GLOBAL_CONSTRAINT_SEPARATOR);
                    }
                    return depth;
                };
                int maxDepth = 0;
                nodep->foreachMember([&](AstClass* const, AstConstraint* const constrp) {
                    maxDepth = std::max(maxDepth, constraintDepth(constrp));
                });
                AstTask* const setupAllTaskp = getCreateConstraintSetupFunc(nodep);
                for (int d = maxDepth; d >= 0; --d) {
                    nodep->foreachMember(
                        [&](AstClass* const classp, AstConstraint* const constrp) {
                            if (constraintDepth(constrp) != d) return;
                            AstTask* const taskp = VN_AS(constrp->user2p(), Task);
                            AstTaskRef* const setupTaskRefp
                                = new AstTaskRef{constrp->fileline(), taskp};
                            setupTaskRefp->classOrPackagep(classp);
                            setupAllTaskp->addStmtsp(setupTaskRefp->makeStmt());
                        });
                }
            }
            // For derived classes: clone write_var calls from parent's randomize()
            if (nodep->extendsp()) {
                AstClass* parentClassp = nodep->extendsp()->classp();
                while (parentClassp) {
                    AstFunc* const parentRandomizep
                        = VN_CAST(m_memberMap.findMember(parentClassp, "randomize"), Func);
                    if (parentRandomizep && parentRandomizep->stmtsp()) {
                        // Clone write_var statements from parent (stop at clearConstraints)
                        for (AstNode* stmtp = parentRandomizep->stmtsp(); stmtp;
                             stmtp = stmtp->nextp()) {
                            bool foundClearConstraints = false;
                            stmtp->foreach([&](AstCMethodHard* methodp) {
                                if (methodp->method() == VCMethod::RANDOMIZER_WRITE_VAR
                                    || methodp->method() == VCMethod::RANDOMIZER_MARK_RANDC) {
                                    AstNode* const clonep = stmtp->cloneTree(false);
                                    const auto nestedIt
                                        = m_nestedRandomizeArgs.find(parentRandomizep);
                                    if (nestedIt != m_nestedRandomizeArgs.end()) {
                                        clonep->foreach([&](AstVarRef* const refp) {
                                            if (refp->varp() == nestedIt->second)
                                                refp->varp(nestedp);
                                        });
                                    }
                                    randomizep->addStmtsp(clonep);
                                } else if (methodp->method()
                                           == VCMethod::RANDOMIZER_CLEARCONSTRAINTS) {
                                    foundClearConstraints = true;
                                }
                            });
                            if (foundClearConstraints) break;
                        }
                    }
                    parentClassp
                        = parentClassp->extendsp() ? parentClassp->extendsp()->classp() : nullptr;
                }
            }
            AstNode* const initialClearp = implementConstraintsClear(fl, genp);
            randomizep->addStmtsp(initialClearp);

            // Restrict enum variables in solver to valid members only
            {
                AstNodeModule* const genModp = VN_AS(genp->user2p(), NodeModule);
                // Emit enum range hard constraint for a single variable
                const auto emitEnumConstraint = [&](const std::string& smtName,
                                                    AstEnumDType* const enumDtp,
                                                    bool uniformEligible) {
                    const int width = enumDtp->width();
                    std::string constraint = "(__Vbv (or";
                    bool first = true;
                    for (AstEnumItem* itemp = enumDtp->itemsp(); itemp;
                         itemp = VN_AS(itemp->nextp(), EnumItem)) {
                        const AstConst* const vconstp = VN_AS(itemp->valuep(), Const);
                        constraint += " (= " + smtName + " (_ bv" + cvtToStr(vconstp->toUInt())
                                      + " " + cvtToStr(width) + "))";
                    }
                    constraint += "))";
                    AstCMethodHard* const callp = new AstCMethodHard{
                        fl, new AstVarRef{fl, genModp, genp, VAccess::READWRITE},
                        VCMethod::RANDOMIZER_HARD,
                        new AstCExpr{fl, AstCExpr::Pure{}, "\"" + constraint + "\""}};
                    callp->dtypeSetVoid();
                    randomizep->addStmtsp(callp->makeStmt());
                    if (!uniformEligible || width > 64) return;
                    for (AstEnumItem* itemp = enumDtp->itemsp(); itemp;
                         itemp = VN_AS(itemp->nextp(), EnumItem)) {
                        const AstConst* const vconstp = VN_AS(itemp->valuep(), Const);
                        if (vconstp->num().isFourState()) continue;
                        AstCMethodHard* const uniformp = new AstCMethodHard{
                            fl, new AstVarRef{fl, genModp, genp, VAccess::READWRITE},
                            VCMethod::RANDOMIZER_UNIFORM_VALUE};
                        uniformp->dtypeSetVoid();
                        uniformp->addPinsp(new AstConst{fl, AstConst::String{}, smtName});
                        uniformp->addPinsp(new AstConst{fl, static_cast<uint32_t>(width)});
                        uniformp->addPinsp(
                            new AstConst{fl, AstConst::Unsized64{}, vconstp->toUQuad()});
                        uniformp->addPinsp(new AstConst{fl, static_cast<uint32_t>(first)});
                        randomizep->addStmtsp(uniformp->makeStmt());
                        first = false;
                    }
                };
                // Recursively emit enum constraints for sub-object members
                std::function<void(AstClass*, const std::string&)> addSubObjEnumConstraints
                    = [&](AstClass* classp, const std::string& pathPrefix) {
                          classp->foreachMember([&](AstClass*, AstVar* subVarp) {
                              if (!subVarp->rand().isRandomizable()) return;
                              const std::string smtName = pathPrefix + "." + subVarp->name();
                              AstEnumDType* const enumDtp
                                  = VN_CAST(subVarp->dtypep()->skipRefToEnump(), EnumDType);
                              if (enumDtp) {
                                  // Do not emit when enum isn't constrained
                                  if (!subVarp->user3()) return;
                                  emitEnumConstraint(smtName, enumDtp, false);
                                  return;
                              }
                              if (!subVarp->globalConstrained()) return;
                              const AstNodeDType* const subDtypep = subVarp->dtypep()->skipRefp();
                              const AstClassRefDType* const subClassRefp
                                  = VN_CAST(subDtypep, ClassRefDType);
                              if (!subClassRefp) return;
                              addSubObjEnumConstraints(subClassRefp->classp(), smtName);
                          });
                      };
                nodep->foreachMember([&](AstClass*, AstVar* memberVarp) {
                    // Direct enum members
                    if (memberVarp->user3()) {
                        AstEnumDType* const enumDtp
                            = VN_CAST(memberVarp->dtypep()->skipRefToEnump(), EnumDType);
                        if (enumDtp) emitEnumConstraint(memberVarp->name(), enumDtp, true);
                    }
                    // Enum members inside globalConstrained sub-objects
                    if (memberVarp->globalConstrained()) {
                        const AstNodeDType* const dtypep = memberVarp->dtypep()->skipRefp();
                        const AstClassRefDType* const classRefp = VN_CAST(dtypep, ClassRefDType);
                        if (!classRefp) return;
                        addSubObjEnumConstraints(classRefp->classp(), memberVarp->name());
                    }
                });
            }

            AstTask* setupAllTaskp = getCreateConstraintSetupFunc(nodep);
            AstTaskRef* const setupTaskRefp = new AstTaskRef{fl, setupAllTaskp};
            randomizep->addStmtsp(setupTaskRefp->makeStmt());

            AstNodeModule* const genModp = VN_AS(genp->user2p(), NodeModule);

            AstCExpr* const solverCallp = new AstCExpr{fl};
            solverCallp->dtypeSetBit();
            solverCallp->add(new AstVarRef{fl, genModp, genp, VAccess::READWRITE});
            solverCallp->add(".next(__Vm_rng)");
            const auto sizeArraysIt = m_sizeConstrainedArrays.find(nodep);
            const bool needsSizePhase
                = sizeArraysIt != m_sizeConstrainedArrays.end() && !sizeArraysIt->second.empty();
            if (needsSizePhase) {
                AstVar* const sizeOkVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vsize_ok",
                                                      nodep->findBasicDType(VBasicDTypeKwd::BIT)};
                sizeOkVarp->funcLocal(true);
                randomizep->addStmtsp(sizeOkVarp);

                AstVar* const finalOkVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vfinal_ok",
                                                       nodep->findBasicDType(VBasicDTypeKwd::BIT)};
                finalOkVarp->funcLocal(true);
                randomizep->addStmtsp(finalOkVarp);

                // First pass: solve size variables (and other constraints) to determine sizes
                randomizep->addStmtsp(
                    new AstAssign{fl, new AstVarRef{fl, sizeOkVarp, VAccess::WRITE}, solverCallp});

                // Resize constrained arrays before rebuilding constraints
                if (AstTask* const resizeAllTaskp
                    = VN_AS(m_memberMap.findMember(nodep, "__Vresize_constrained_arrays"), Task)) {
                    AstTaskRef* const resizeTaskRefp = new AstTaskRef{fl, resizeAllTaskp};
                    AstIf* const ifp = new AstIf{fl, new AstVarRef{fl, sizeOkVarp, VAccess::READ},
                                                 resizeTaskRefp->makeStmt(), nullptr};
                    randomizep->addStmtsp(ifp);
                }

                // Refresh array element tables after resize
                for (AstVar* const arrVarp : sizeArraysIt->second) {
                    // Array elements of class data type are passed to the solver as separate
                    // variables, so passing the original array variable is redundant, because it
                    // won't be referenced
                    const uint32_t unpackedDims = arrVarp->dtypep()->dimensions(false).second;
                    if (isDynArrOfClassTypeRecurse(arrVarp->dtypep())) {
                        if (unpackedDims > 1) {
                            arrVarp->v3warn(
                                E_UNSUPPORTED,
                                "Unsupported: Nested array element access in global constraint");
                        }
                        continue;
                    }
                    AstCMethodHard* const methodp = new AstCMethodHard{
                        fl, new AstVarRef{fl, genModp, genp, VAccess::READWRITE},
                        VCMethod::RANDOMIZER_WRITE_VAR};
                    methodp->dtypeSetVoid();

                    AstNodeModule* const classp = VN_AS(arrVarp->user2p(), NodeModule);
                    AstVarRef* const varRefp = new AstVarRef{fl, classp, arrVarp, VAccess::WRITE};
                    varRefp->classOrPackagep(classp);
                    methodp->addPinsp(varRefp);

                    const size_t width = arrayElementDTypep(arrVarp->dtypep())->width();

                    methodp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, width});
                    AstNodeExpr* const varnamep = new AstCExpr{
                        fl, AstCExpr::Pure{}, "\"" + arrVarp->name() + "\"", arrVarp->width()};
                    varnamep->dtypep(arrVarp->dtypep());
                    methodp->addPinsp(varnamep);
                    methodp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, unpackedDims});
                    const RandomizeMode randMode = {.asInt = arrVarp->user1()};
                    if (randMode.usesMode) {
                        methodp->addPinsp(new AstConst{fl, AstConst::Unsized64{}, randMode.index});
                    }

                    // The first size solve can already reference array elements. Register even
                    // empty arrays before that solve, and retain the refresh after resizing.
                    initialClearp->addHereThisAsNext(methodp->cloneTree(false)->makeStmt());
                    randomizep->addStmtsp(methodp->makeStmt());
                    if (arrVarp->lifetime().isStatic()) {
                        AstCMethodHard* const markp = new AstCMethodHard{
                            fl, new AstVarRef{fl, genModp, genp, VAccess::READWRITE},
                            VCMethod::RANDOMIZER_MARK_VAR_STATIC, varnamep->cloneTree(false)};
                        markp->dtypeSetVoid();
                        initialClearp->addHereThisAsNext(markp->cloneTree(false)->makeStmt());
                        randomizep->addStmtsp(markp->makeStmt());
                    }
                }

                // Rebuild constraints after resize and pin size variables
                randomizep->addStmtsp(implementConstraintsClear(fl, genp));
                AstTaskRef* const setupTaskRefp2 = new AstTaskRef{fl, setupAllTaskp};
                randomizep->addStmtsp(setupTaskRefp2->makeStmt());

                for (AstVar* const arrVarp : sizeArraysIt->second) {
                    AstVar* const sizeVarp = VN_CAST(arrVarp->user4p(), Var);
                    if (!sizeVarp) continue;
                    AstCMethodHard* const pinp = new AstCMethodHard{
                        fl, new AstVarRef{fl, genModp, genp, VAccess::READWRITE},
                        VCMethod::RANDOMIZER_PIN_VAR};
                    pinp->dtypeSetVoid();
                    AstCExpr* const namep
                        = new AstCExpr{fl, AstCExpr::Pure{}, "\"" + sizeVarp->name() + "\""};
                    namep->dtypeSetUInt32();
                    pinp->addPinsp(namep);
                    pinp->addPinsp(new AstConst{fl, AstConst::Unsized64{},
                                                static_cast<uint64_t>(sizeVarp->width())});
                    // sizeVarp may live in a base class when the constrained
                    // array is inherited; route VarRef through its declaring
                    // class so V3Scope can resolve it.
                    AstVarRef* const sizeVarRefp = new AstVarRef{fl, sizeVarp, VAccess::READ};
                    sizeVarRefp->classOrPackagep(VN_AS(sizeVarp->user2p(), NodeModule));
                    pinp->addPinsp(sizeVarRefp);
                    randomizep->addStmtsp(pinp->makeStmt());
                }

                // Final pass: solve full constraints with sizes pinned
                AstCExpr* const solverCallp2 = new AstCExpr{fl};
                solverCallp2->dtypeSetBit();
                solverCallp2->add(new AstVarRef{fl, genModp, genp, VAccess::READWRITE});
                solverCallp2->add(".next(__Vm_rng)");
                randomizep->addStmtsp(new AstAssign{
                    fl, new AstVarRef{fl, finalOkVarp, VAccess::WRITE}, solverCallp2});

                beginValp = new AstAnd{fl, new AstVarRef{fl, sizeOkVarp, VAccess::READ},
                                       new AstVarRef{fl, finalOkVarp, VAccess::READ}};
            } else {
                beginValp = solverCallp;
            }
            if (randModeVarp) {
                AstNodeModule* const randModeClassp = VN_AS(randModeVarp->user2p(), Class);
                AstNodeFTask* const newp
                    = VN_AS(m_memberMap.findMember(randModeClassp, "new"), NodeFTask);
                UASSERT_OBJ(newp, randModeClassp, "No new() in class");
                if (m_ctorRandModeBindings.emplace(newp, genp).second) {
                    addSetRandMode(newp, genp, randModeVarp);
                }
            }
            if (AstVar* const staticRandModeVarp = getStaticRandModeVar(nodep)) {
                // Wire the shared static rand_mode queue into the class generator.
                AstNodeFTask* const newp = VN_AS(m_memberMap.findMember(nodep, "new"), NodeFTask);
                UASSERT_OBJ(newp, nodep, "No new() in class");
                if (m_ctorStaticRandModeBindings.emplace(newp, genp).second) {
                    addSetStaticRandMode(newp, genp, staticRandModeVarp);
                }
            }
        } else {
            beginValp = new AstConst{fl, AstConst::WidthedValue{}, 32, 1};
        }

        AstFunc* const basicRandomizep
            = V3Randomize::newRandomizeFunc(m_memberMap, nodep, BASIC_RANDOMIZE_FUNC_NAME);
        addBasicRandomizeBody(basicRandomizep, nodep, randModeVarp);
        // A basicFirst owner basic-randomizes first, then the solver overrides the
        // constrained leaves, so a globally-constrained leaf (not user3) is still
        // basic-randomized when its type is randomized standalone.
        AstVarRef* const fvarRefp = new AstVarRef{fl, fvarp, VAccess::WRITE};
        AstAssign* const firstAssignp = new AstAssign{
            fl, fvarRefp, basicFirst ? new AstFuncRef{fl, basicRandomizep} : beginValp};
        if (basicFirst) {
            // The size and element solver calls above are statements, not part
            // of beginValp. Basic randomization must precede both solver phases.
            if (afterPrep)
                afterPrep->addNextHere(firstAssignp);
            else
                randomizep->stmtsp()->addHereThisAsNext(firstAssignp);
        } else {
            randomizep->addStmtsp(firstAssignp);
        }

        const auto sizeArraysIt = m_sizeConstrainedArrays.find(nodep);
        const bool needsSizePhase
            = sizeArraysIt != m_sizeConstrainedArrays.end() && !sizeArraysIt->second.empty();
        // Size-only resize fallback (no element constraint, so no two-pass phase).
        // Must run after the solver .next() that sets the size variable; emit it
        // after whichever assignment below holds the solver call.
        const auto emitResizeFallback = [&]() {
            if (needsSizePhase) return;
            if (AstTask* const resizeAllTaskp
                = VN_AS(m_memberMap.findMember(nodep, "__Vresize_constrained_arrays"), Task)) {
                AstTaskRef* const resizeTaskRefp = new AstTaskRef{fl, resizeAllTaskp};
                randomizep->addStmtsp(new AstIf{fl, new AstVarRef{fl, fvarp, VAccess::READ},
                                                resizeTaskRefp->makeStmt()});
            }
        };
        if (!basicFirst) emitResizeFallback();

        AstVarRef* const fvarRefReadp = fvarRefp->cloneTree(false);
        fvarRefReadp->access(VAccess::READ);

        AstNodeExpr* const secondHalfp
            = basicFirst ? beginValp : new AstFuncRef{fl, basicRandomizep};
        randomizep->addStmtsp(new AstAssign{fl, fvarRefp->cloneTree(false),
                                            new AstLogAnd{fl, fvarRefReadp, secondHalfp}});

        if (basicFirst) emitResizeFallback();

        // Solver-backed randomization writes only 0/1 values. Explicitly cast constrained
        // four-state members and array elements to their two-state equivalents after a
        // successful solve so V3Fourstate clears the split X/Z plane. Unconstrained members are
        // already cleared by the basic randomization assignments.
        if (v3Global.opt.fourstate()) {
            AstNode* clearFourstatep = nullptr;
            nodep->foreachMember([&](AstClass* const ownerp, AstVar* const varp) {
                if (!varp->rand().isRandomizable() || !varp->user3()) return;
                clearFourstatep = AstNode::addNextNull(
                    clearFourstatep,
                    newClearFourstateValuep(new AstVarRef{fl, ownerp, varp, VAccess::READWRITE}));
            });
            if (clearFourstatep) {
                AstIf* const clearIfp
                    = new AstIf{fl, new AstVarRef{fl, fvarp, VAccess::READ}, clearFourstatep};
                randomizep->addStmtsp(clearIfp);
                lowerRandomizeLoops(randomizep, clearIfp, "__VfourstateClear");
            }
        }

        AstNode* const beforePostp = randomizep->stmtsp()->lastp();
        if (needsSizePhase || classHasRandClassMembers(nodep)) {
            m_checkpointFunctions.push_back({nodep, randomizep, afterPrep, beforePostp, fvarp});
        }
        // Call nested post_randomize on rand class-type members (IEEE 18.4.1)
        if (classHasRandClassMembers(nodep)) {
            AstTask* const postTaskp = getCreateNestedCallbackTask(nodep, "post");
            populateNestedCallbackTask(postTaskp, nodep, "post_randomize");
            randomizep->addStmtsp((new AstTaskRef{fl, postTaskp})->makeStmt());
        }

        addPrePostCall(nodep, randomizep, "post_randomize");
        guardPostCallbacks(beforePostp, fvarp, nestedp);
        nodep->user1(false);
    }
    void visit(AstRandCase* nodep) override {
        // RANDCASE
        //   CASEITEM expr1 : stmt1
        //   CASEITEM expr2 : stmt2
        // ->
        //   tmp = URandomRange{0, num} + 1   // + 1 so weight 0 means never
        //   if (tmp < expr1) stmt1;
        //   else if (tmp < (expr2 + expr1)) stmt1;
        //   else warning
        // Note this code assumes that the expressions after V3Const are fast to compute
        // Optimize: we would be better with a binary search tree to reduce ifs that execute
        UINFOTREE(9, nodep, "", "rcin:");
        AstNodeDType* const sumDTypep = nodep->findUInt64DType();

        FileLine* const fl = nodep->fileline();
        const std::string name = "__Vrandcase" + cvtToStr(m_randCaseNum++);
        AstVar* const randVarp = new AstVar{fl, VVarType::BLOCKTEMP, name, sumDTypep};
        randVarp->noSubst(true);
        randVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        if (m_ftaskp) randVarp->funcLocal(true);
        AstNodeExpr* sump = new AstConst{fl, AstConst::WidthedValue{}, 64, 0};
        AstNodeIf* const firstIfsp
            = new AstIf{fl, new AstConst{fl, AstConst::BitFalse{}}, nullptr, nullptr};
        AstNodeIf* ifsp = firstIfsp;

        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            AstNodeExpr* const condp = itemp->condsp()->unlinkFrBack();
            sump
                = new AstAdd{condp->fileline(), sump, new AstExtend{itemp->fileline(), condp, 64}};
            AstNode* const stmtsp
                = itemp->stmtsp() ? itemp->stmtsp()->unlinkFrBackWithNext() : nullptr;
            AstVarRef* const randVarRefp = new AstVarRef{fl, randVarp, VAccess::WRITE};
            AstNodeIf* const newifp
                = new AstIf{itemp->fileline(),
                            new AstLte{condp->fileline(), randVarRefp, sump->cloneTreePure(true)},
                            stmtsp, nullptr};
            ifsp->addElsesp(newifp);
            ifsp = newifp;
        }
        AstDisplay* dispp = new AstDisplay{
            fl, VDisplayType::DT_ERROR, "All randcase items had 0 weights (IEEE 1800-2023 18.16)",
            nullptr, nullptr};
        UASSERT_OBJ(m_modp, nodep, "randcase not under module");
        dispp->fmtp()->timeunit(m_modp->timeunit());
        ifsp->addElsesp(dispp);

        AstNode* const newp = randVarp;
        AstNodeExpr* randp = new AstRand{fl, nullptr, false};
        randp->dtypeSetUInt64();
        AstVarRef* const randVarRefp = new AstVarRef{fl, randVarp, VAccess::WRITE};
        newp->addNext(new AstAssign{fl, randVarRefp,
                                    new AstAdd{fl, new AstConst{fl, AstConst::Unsized64{}, 1},
                                               new AstModDiv{fl, randp, sump}}});
        newp->addNext(firstIfsp);
        if (debug() >= 9) newp->dumpTreeAndNext(cout, "-  rcnew: ");
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        if (nodep->name() == "rand_mode") {
            AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall);
            AstNodeExpr* const fromp = methodCallp ? methodCallp->fromp() : nullptr;
            const RandModeTarget randModeTarget = RandModeTarget::get(fromp, m_modp);
            UASSERT_OBJ(randModeTarget.classp, nodep,
                        "Should have checked in RandomizeMarkVisitor");
            AstVar* const receiverp = randModeTarget.receiverp;
            const bool isClassLevel = !(receiverp && receiverp->rand().isRand());
            // Class-level rand_mode(N) must also flush the shared static array.
            AstNode* classLevelStaticLoopp = nullptr;
            if (isClassLevel && nodep->argsp()) {
                if (AstVar* const sVarp = getStaticRandModeVar(randModeTarget.classp)) {
                    FileLine* const fl = nodep->fileline();
                    AstNodeExpr* const staticLhsp
                        = makeModeAssignLhs(fl, randModeTarget.classp, nullptr, sVarp);
                    AstNodeExpr* const argClonep = nodep->argsp()->exprp()->cloneTreePure(false);
                    classLevelStaticLoopp = makeModeSetLoop(fl, staticLhsp, argClonep, m_ftaskp);
                }
            }
            const bool receiverIsStaticRand
                = receiverp && receiverp->rand().isRand() && receiverp->lifetime().isStatic();
            AstVar* const randModeVarp = receiverIsStaticRand
                                             ? getStaticRandModeVar(randModeTarget.classp)
                                             : getRandModeVarFromClass(randModeTarget.classp);
            if (!randModeVarp) {
                UASSERT_OBJ(isClassLevel && classLevelStaticLoopp, nodep,
                            "Per-instance rand_mode var missing without static fallback");
                UASSERT_OBJ(VN_IS(nodep->backp(), StmtExpr), nodep, "Should be a statement");
                m_stmtp->replaceWith(classLevelStaticLoopp);
                pushDeletep(m_stmtp);
                return;
            }
            AstNodeExpr* const lhsp = makeModeAssignLhs(nodep->fileline(), randModeTarget.classp,
                                                        randModeTarget.fromp, randModeVarp);
            replaceWithModeAssignAndAppend(
                nodep, receiverp && receiverp->rand().isRand() ? receiverp : nullptr, lhsp,
                classLevelStaticLoopp);
            return;
        }

        if (nodep->name() == "constraint_mode") {
            AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall);
            AstNodeExpr* fromp = methodCallp ? methodCallp->fromp() : nullptr;
            AstConstraint* constrp = nullptr;
            AstClass* classp = VN_CAST(m_modp, Class);
            if (AstConstraintRef* const constrRefp = VN_CAST(fromp, ConstraintRef)) {
                constrp = constrRefp->constrp();
                if (constrRefp->fromp()) {
                    fromp = constrRefp->fromp();
                    classp = VN_AS(fromp->dtypep()->skipRefp(), ClassRefDType)->classp();
                }
            } else if (fromp) {
                classp = VN_AS(fromp->dtypep()->skipRefp(), ClassRefDType)->classp();
            }
            UASSERT_OBJ(classp, nodep, "Failed to find class");
            // Use correct mode variable based on whether constraint is static
            AstVar* const constraintModeVarp = (constrp && constrp->isStatic())
                                                   ? getStaticConstraintModeVar(classp)
                                                   : getConstraintModeVar(classp);
            AstNodeExpr* const lhsp
                = makeModeAssignLhs(nodep->fileline(), classp, fromp, constraintModeVarp);
            replaceWithModeAssign(nodep, constrp, lhsp);
            return;
        }

        if (nodep->name() != "randomize") {
            // Iterate children so nested rand_mode/constraint_mode/randomize calls
            // inside function arguments are still visited and transformed
            iterateChildren(nodep);
            return;
        }

        if (nodep->classOrPackagep() && nodep->classOrPackagep()->name() == "std") {
            // Handle std::randomize; create wrapper function that calls basicStdRandomization on
            // each varref argument, then transform nodep to call that wrapper
            const bool inStaticContext = m_ftaskp && m_ftaskp->isStatic();
            AstVar* const stdrand = createStdRandomGenerator(m_modp);
            AstFunc* const randomizeFuncp
                = V3Randomize::newRandomizeStdFunc(m_modp, m_inlineUniqueStdName.get(nodep));
            // When called from a static function, mark helper and stdrand as static
            // so V3Class moves them to __Vclpkg alongside the calling function
            if (inStaticContext) {
                stdrand->lifetime(VLifetime::STATIC_EXPLICIT);
                randomizeFuncp->isStatic(true);
            }
            randomizeFuncp->addStmtsp(
                new AstAssign{nodep->fileline(),
                              new AstVarRef{nodep->fileline(), VN_AS(randomizeFuncp->fvarp(), Var),
                                            VAccess::WRITE},
                              new AstConst{nodep->fileline(), AstConst::WidthedValue{}, 32, 1}});
            std::unique_ptr<CaptureVisitor> withCapturep;
            AstNode* enumConstraintsp = nullptr;
            int argn = 0;
            AstWith* const withp = nodep->withp();
            for (const AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
                AstNodeExpr* const exprp = argp->exprp();
                AstCMethodHard* const basicMethodp = new AstCMethodHard{
                    nodep->fileline(),
                    new AstVarRef{nodep->fileline(), stdrand, VAccess::READWRITE},
                    VCMethod::RANDOMIZER_BASIC_STD_RANDOMIZATION};
                AstVar* const refvarp
                    = new AstVar{exprp->fileline(), VVarType::MEMBER,
                                 "__Varg"s + std::to_string(++argn), exprp->dtypep()};
                refvarp->setStdRandomizeArg();
                // Replace argument occurrences in 'with' clause with __Varg* reference.
                if (withp) {
                    withp->foreach([&](AstNodeExpr* exp) {
                        if (isSimilarNode(exp, exprp)) {
                            AstVarRef* const replaceVar
                                = new AstVarRef{exprp->fileline(), refvarp, VAccess::READWRITE};
                            exp->replaceWith(replaceVar);
                            replaceVar->user1(exp->user1());
                            replaceVar->varp()->user2p(m_modp);
                            VL_DO_DANGLING(pushDeletep(exp), exp);
                        }
                    });
                }
                refvarp->direction(VDirection::REF);
                refvarp->funcLocal(true);
                refvarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                refvarp->user2p(m_modp);
                randomizeFuncp->addStmtsp(refvarp);

                // std::randomize must select a declared enum value, including
                // when the user supplies no explicit with-clause restriction.
                if (AstEnumDType* const enumDtp
                    = VN_CAST(exprp->dtypep()->skipRefToEnump(), EnumDType)) {
                    AstNodeExpr* validp = nullptr;
                    for (AstEnumItem* itemp = enumDtp->itemsp(); itemp;
                         itemp = VN_AS(itemp->nextp(), EnumItem)) {
                        AstVarRef* const refp
                            = new AstVarRef{exprp->fileline(), refvarp, VAccess::READ};
                        refp->user1(true);
                        AstEq* const equalp
                            = new AstEq{exprp->fileline(), refp,
                                        VN_AS(itemp->valuep(), Const)->cloneTree(false)};
                        equalp->user1(true);
                        if (validp) {
                            AstOr* const orp = new AstOr{exprp->fileline(), validp, equalp};
                            orp->user1(true);
                            validp = orp;
                        } else {
                            validp = equalp;
                        }
                    }
                    UASSERT_OBJ(validp, enumDtp, "Enum without items");
                    enumConstraintsp = AstNode::addNext(
                        enumConstraintsp, new AstConstraintExpr{exprp->fileline(), validp});
                }

                const size_t width = exprp->width();
                basicMethodp->addPinsp(
                    new AstVarRef{exprp->fileline(), refvarp, VAccess::READWRITE});

                basicMethodp->addPinsp(
                    new AstConst{nodep->fileline(), AstConst::Unsized64{}, width});
                basicMethodp->dtypeSetBit();

                randomizeFuncp->addStmtsp(new AstAssign{
                    nodep->fileline(),
                    new AstVarRef{nodep->fileline(), VN_AS(randomizeFuncp->fvarp(), Var),
                                  VAccess::WRITE},
                    new AstAnd{nodep->fileline(),
                               new AstVarRef{nodep->fileline(),
                                             VN_AS(randomizeFuncp->fvarp(), Var), VAccess::READ},
                               basicMethodp}});
            }
            if (withp || enumConstraintsp) {
                FileLine* const fl = nodep->fileline();
                if (withp) {
                    withCapturep = std::make_unique<CaptureVisitor>(withp->exprp(), m_modp,
                                                                    nullptr, inStaticContext);
                    withCapturep->addFunctionArguments(randomizeFuncp);
                }
                // Clear old constraints and variables for std::randomize with clause
                if (stdrand) {
                    randomizeFuncp->addStmtsp(
                        implementConstraintsClearAll(randomizeFuncp->fileline(), stdrand));
                }
                AstNode* capturedTreep = withp ? withp->exprp()->unlinkFrBackWithNext() : nullptr;
                if (enumConstraintsp)
                    capturedTreep = AstNode::addNext(capturedTreep, enumConstraintsp);
                randomizeFuncp->addStmtsp(capturedTreep);
                {
                    expandUniqueElementList(capturedTreep);
                    ConstraintExprVisitor{nullptr, m_memberMap, capturedTreep, randomizeFuncp,
                                          stdrand, nullptr,     m_writtenVars, nullptr};
                }
                AstCExpr* const solverCallp = new AstCExpr{fl};
                solverCallp->dtypeSetBit();
                solverCallp->add(new AstVarRef{fl, stdrand, VAccess::READWRITE});
                solverCallp->add(".next()");
                AstVar* const fvarp = VN_AS(randomizeFuncp->fvarp(), Var);
                AstNodeExpr* const andExprp
                    = new AstAnd{fl, new AstVarRef{fl, fvarp, VAccess::READ}, solverCallp};
                randomizeFuncp->addStmtsp(
                    new AstAssign{fl, new AstVarRef{fl, fvarp, VAccess::WRITE}, andExprp});
                // Remove With nodes as processed
                if (withp) VL_DO_DANGLING(withp->unlinkFrBack()->deleteTree(), withp);
            }
            // Replace the node with a call to that function
            nodep->name(randomizeFuncp->name());
            nodep->taskp(randomizeFuncp);
            nodep->dtypeFrom(randomizeFuncp->dtypep());
            if (VN_IS(m_modp, Class)) nodep->classOrPackagep(m_modp);
            if (withCapturep) nodep->addArgsp(withCapturep->getArgs());
            UINFOTREE(9, nodep, "", "std::rnd-call");
            UINFOTREE(9, randomizeFuncp, "", "std::rnd-func");
            return;
        }
        handleRandomizeArgs(nodep);

        AstWith* const withp = nodep->withp();
        if (!withp) {
            iterateChildren(nodep);
            wrapRandomizeCallWithNullGuard(nodep);
            return;
        }
        withp->unlinkFrBack();
        iterateChildren(nodep);

        AstClass* classp = nullptr;
        if (AstMethodCall* const callp = VN_CAST(nodep, MethodCall)) {
            const AstNodeDType* const fromDTypep = callp->fromp()->dtypep();
            UASSERT_OBJ(fromDTypep, callp->fromp(), "Object dtype is not linked");
            const AstClassRefDType* const classrefdtypep
                = VN_CAST(fromDTypep->skipRefp(), ClassRefDType);
            UASSERT_OBJ(classrefdtypep, callp->fromp(),
                        "Randomize called on expression of non-class type "
                            << fromDTypep->skipRefp()->prettyDTypeNameQ()
                            << " (it should be detected earlier)");
            classp = classrefdtypep->classp();
            UASSERT_OBJ(classp, classrefdtypep, "Class type is unlinked to its ref type");
        } else {
            classp = VN_CAST(m_modp, Class);
            UASSERT_OBJ(classp, m_modp, "Module not class, should have failed in V3Width");
        }
        if (classp->user1()) {
            // We need to first ensure that the class constraints are transformed
            // NOTE: This is safe only because AstClass visit function overwrites all
            // nesting-dependent state variables
            iterate(classp);
        }

        AstVar* const classGenp = getRandomGenerator(classp);
        AstVar* const localGenp
            = new AstVar{nodep->fileline(), VVarType::BLOCKTEMP, "randomizer",
                         classp->findBasicDType(VBasicDTypeKwd::RANDOM_GENERATOR)};
        localGenp->funcLocal(true);

        const bool consumerFunction = v3Global.opt.outputGroupsLibrary() > 0
                                      && EmitCUtil::modInLibrary(classp) && m_modp != classp;
        const string randomizeName = v3Global.opt.outputGroupsLibrary() > 0
                                         ? m_libraryInlineUniqueNames.getStable(nodep)
                                         : m_inlineUniqueNames.get(nodep);
        AstFunc* const randomizeFuncp
            = consumerFunction
                  ? V3Randomize::newRandomizeStdFunc(m_modp, randomizeName)
                  : V3Randomize::newRandomizeFunc(m_memberMap, classp, randomizeName, false);
        AstVar* receiverp = nullptr;
        if (consumerFunction) {
            randomizeFuncp->isStatic(true);
            receiverp = new AstVar{nodep->fileline(), VVarType::VAR, "__Vtarget",
                                   VN_AS(nodep, MethodCall)->fromp()->dtypep()};
            receiverp->direction(VDirection::INPUT);
            receiverp->funcLocal(true);
            receiverp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            randomizeFuncp->addStmtsp(receiverp);
            m_consumerFunctions.push_back({classp, randomizeFuncp, receiverp});
        }

        // A base-handle `randomize() with` must still reach a derived
        // pre/post_randomize. Route them through per-class virtual wrappers
        // when the static handle type participates in inheritance.
        const std::pair<bool, bool> prePostWrap
            = m_stablePrePostClasses.count(classp) ? std::pair<bool, bool>{true, true}
              : classp->isExtended()               ? buildPrePostVirtualWrappers(classp)
                                                   : std::pair<bool, bool>{false, false};
        if (prePostWrap.first) {
            addVirtualPrePostCall(randomizeFuncp, classp, "pre_randomize");
        } else {
            addPrePostCall(classp, randomizeFuncp, "pre_randomize");
        }

        // Call nested pre_randomize on rand class-type members (IEEE 18.4.1)
        if (classHasRandClassMembers(classp)) {
            AstTask* const preTaskp = getCreateNestedCallbackTask(classp, "pre");
            if (!preTaskp->stmtsp()) {
                populateNestedCallbackTask(preTaskp, classp, "pre_randomize");
            }
            randomizeFuncp->addStmtsp((new AstTaskRef{nodep->fileline(), preTaskp})->makeStmt());
        }

        // Detach the expression and prepare variable copies
        AstNode* const afterPrep
            = randomizeFuncp->stmtsp() ? randomizeFuncp->stmtsp()->lastp() : nullptr;
        const AstMethodCall* const methodCallp = VN_CAST(nodep, MethodCall);
        const bool receiverIsTarget = !methodCallp || VN_IS(methodCallp->fromp(), ThisRef);
        const CaptureVisitor captured{withp->exprp(), m_modp, classp, false, receiverIsTarget};
        // Add function arguments
        captured.addFunctionArguments(randomizeFuncp);

        // Clone write_var/mark_randc calls from main randomize() for
        // path-connected variables.  Reused after the size pass to refresh
        // array element tables post-resize.
        const auto cloneWriteVarCalls = [&]() -> AstNode* {
            AstNode* stmtsp = nullptr;
            AstFunc* const mainRandomizep
                = VN_CAST(m_memberMap.findMember(classp, "randomize"), Func);
            if (mainRandomizep && mainRandomizep->stmtsp()) {
                const auto nestedIt = m_nestedRandomizeArgs.find(mainRandomizep);
                for (AstNode* stmtp = mainRandomizep->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                    bool foundClearConstraints = false;
                    stmtp->foreach([&](AstCMethodHard* methodp) {
                        if (methodp->method() == VCMethod::RANDOMIZER_WRITE_VAR
                            || methodp->method() == VCMethod::RANDOMIZER_MARK_RANDC) {
                            AstNode* const clonep = stmtp->cloneTree(false);
                            // The inline-constraint helper is a new top-level randomize call.
                            // Any guard copied from the ordinary randomize method must not retain
                            // that method's local nested-call flag, which is deleted with the
                            // original function during task lowering.
                            if (nestedIt != m_nestedRandomizeArgs.end()) {
                                std::vector<AstVarRef*> nestedRefps;
                                clonep->foreach([&](AstVarRef* refp) {
                                    if (refp->varp() == nestedIt->second) {
                                        nestedRefps.push_back(refp);
                                    }
                                });
                                for (AstVarRef* const refp : nestedRefps) {
                                    refp->replaceWith(
                                        new AstConst{refp->fileline(), AstConst::BitFalse{}});
                                    VL_DO_DANGLING(pushDeletep(refp), refp);
                                }
                            }
                            stmtsp = AstNode::addNext(stmtsp, clonep);
                        } else if (methodp->method() == VCMethod::RANDOMIZER_CLEARCONSTRAINTS) {
                            foundClearConstraints = true;
                        }
                    });
                    if (foundClearConstraints) break;
                }
            }
            return stmtsp;
        };

        // Add constraints clearing code
        if (classGenp) {
            if (AstNode* const stmtsp = cloneWriteVarCalls()) {
                randomizeFuncp->addStmtsp(stmtsp);
            }
            randomizeFuncp->addStmtsp(
                implementConstraintsClear(randomizeFuncp->fileline(), classGenp));
        }

        randomizeFuncp->addStmtsp(localGenp);

        AstFunc* const basicRandomizeFuncp
            = V3Randomize::newRandomizeFunc(m_memberMap, classp, BASIC_RANDOMIZE_FUNC_NAME);
        AstFuncRef* const basicRandomizeFuncCallp
            = new AstFuncRef{nodep->fileline(), basicRandomizeFuncp};

        // Copy (derive) class constraints if present
        if (classGenp) {
            AstTask* const constrSetupFuncp = getCreateConstraintSetupFunc(classp);
            AstTaskRef* const callp = new AstTaskRef{nodep->fileline(), constrSetupFuncp};
            randomizeFuncp->addStmtsp(callp->makeStmt());
            randomizeFuncp->addStmtsp(new AstAssign{
                nodep->fileline(), new AstVarRef{nodep->fileline(), localGenp, VAccess::WRITE},
                new AstVarRef{nodep->fileline(), VN_AS(classGenp->user2p(), NodeModule), classGenp,
                              VAccess::READ}});
        }

        // Set rand mode if present (not needed if classGenp exists and was copied)
        AstVar* const randModeVarp = getRandModeVarFromClass(classp);
        if (!classGenp && randModeVarp) addSetRandMode(randomizeFuncp, localGenp, randModeVarp);
        if (!classGenp) {
            if (AstVar* const sVarp = getStaticRandModeVar(classp)) {
                addSetStaticRandMode(randomizeFuncp, localGenp, sVarp);
            }
        }

        // Generate constraint setup code and a hardcoded call to the solver
        AstNode* const capturedTreep = withp->exprp()->unlinkFrBackWithNext();
        // Remember where the inline-constraint setup statements start, so they
        // can be moved into the two-pass sizing loop below if needed
        AstNode* withSetupAnchorp = randomizeFuncp->stmtsp();
        while (withSetupAnchorp && withSetupAnchorp->nextp()) {
            withSetupAnchorp = withSetupAnchorp->nextp();
        }
        randomizeFuncp->addStmtsp(capturedTreep);

        // Pre-scan captured tree for .size on dynamic/assoc arrays and replace
        // with size variables, using shared createOrGetSizeVar helper.
        // After CaptureVisitor, fromp() of .size is AstMemberSel (not VarRef),
        // so extract the underlying variable from the MemberSel chain.
        // Collect resize statements to add after solver call, guarded by success.
        AstNode* inlineResizeStmtsp = nullptr;
        // Arrays whose size the inline constraint sets, mapped to the solver
        // name and value expression of their size variable (used to pin the
        // solved size for the second solver pass)
        std::map<AstVar*, std::pair<std::string, AstNodeExpr*>> inlineSizePins;
        {
            std::vector<AstCMethodHard*> sizeMethodps;
            capturedTreep->foreachAndNext([&](AstCMethodHard* methodp) {
                if (methodp->method() == VCMethod::DYN_SIZE
                    || methodp->method() == VCMethod::ASSOC_SIZE) {
                    sizeMethodps.push_back(methodp);
                }
            });
            for (AstCMethodHard* const methodp : sizeMethodps) {
                // Extract array variable from fromp (VarRef or MemberSel after capture)
                AstVar* arrVarp = nullptr;
                AstNodeExpr* const rootExprp = methodp->fromp();
                if (AstMemberSel* memberSelp = VN_CAST(rootExprp, MemberSel)) {
                    arrVarp = memberSelp->varp();
                    while (VN_IS(memberSelp->fromp(), MemberSel)) {
                        memberSelp = VN_CAST(memberSelp->fromp(), MemberSel);
                    }
                    // Only variables that are part of object that randomize is called on shall be
                    // randomized (18.6.1), skip randomization if deepest variable is reference to
                    // __Vthis
                    const AstNodeExpr* fromp = memberSelp->fromp();
                    if (const AstVarRef* varRefp = VN_CAST(fromp, VarRef)) {
                        if (varRefp->varp() == captured.getThisp()) continue;
                    } else {
                        fromp->v3warn(E_UNSUPPORTED, "Unsupported: Unsupported size constraint "
                                                     "inside 'with' statement of type "
                                                         << fromp->dtypep()->prettyTypeName());
                    }
                } else if (AstVarRef* const varRefp = VN_CAST(rootExprp, VarRef)) {
                    arrVarp = varRefp->varp();
                }
                if (!arrVarp) continue;
                // Only handle rand-declared dynamic/assoc array variables
                if (!arrVarp->rand().isRandomizable()) continue;
                // Do not randomize associative array size (IEEE 18.4)
                if (VN_IS(arrVarp->dtypep()->skipRefp(), AssocArrayDType)) continue;
                FileLine* const fl = methodp->fileline();
                bool wasCreated = false;
                AstClass* const varClassp = VN_AS(arrVarp->user2p(), Class);
                AstVar* const sizeVarp = createOrGetSizeVar(varClassp, arrVarp, fl,
                                                            methodp->findIntDType(), wasCreated);
                const bool firstSizeUse = inlineSizePins.find(arrVarp) == inlineSizePins.end();
                if (firstSizeUse) {
                    capturedTreep->addHereThisAsNext(
                        newSizeStateSync(fl, buildMemberSelExprp(rootExprp, sizeVarp),
                                         rootExprp->cloneTree(false)));
                    // Size variables reached through sub-objects need their
                    // full member path, matching the name ConstraintExprVisitor
                    // registers with the solver
                    AstNodeExpr* const pinValueExprp = buildMemberSelExprp(rootExprp, sizeVarp);
                    std::string pinName;
                    if (AstMemberSel* const selp = VN_CAST(pinValueExprp, MemberSel)) {
                        pinName = memberPathName(selp);
                    } else {
                        pinName = sizeVarp->name();
                    }
                    inlineSizePins.emplace(arrVarp, std::make_pair(pinName, pinValueExprp));
                }
                // arrVarp and sizeVarp may live in a base class when the
                // array is inherited; route VarRefs through their declaring
                // class so V3Scope can resolve them.
                // Each inline call needs its own resize/rebuild phase, even if another
                // call (or a class constraint) already created the shared size variable.
                if (firstSizeUse) {
                    AstNodeExpr* const resizeVarRefp = buildMemberSelExprp(rootExprp, arrVarp);
                    AstNodeExpr* const sizeExprp = buildMemberSelExprp(rootExprp, sizeVarp);
                    // Append size >= 0 constraint so ConstraintExprVisitor processes it
                    capturedTreep->addNext(createSizeGteZeroConstraint(fl, sizeVarp, rootExprp));
                    AstCMethodHard* const resizep
                        = new AstCMethodHard{fl, resizeVarRefp, VCMethod::DYN_RESIZE, sizeExprp};
                    resizep->dtypep(methodp->findVoidDType());
                    inlineResizeStmtsp
                        = AstNode::addNext(inlineResizeStmtsp, new AstStmtExpr{fl, resizep});
                }
                AstNodeExpr* const sizeNodeExprp = buildMemberSelExprp(rootExprp, sizeVarp);
                methodp->replaceWith(sizeNodeExprp);
                VL_DO_DANGLING(methodp->deleteTree(), methodp);
            }
        }

        {
            expandUniqueElementList(capturedTreep);
            ConstraintExprVisitor{classp,    m_memberMap,  capturedTreep, randomizeFuncp,
                                  localGenp, randModeVarp, m_writtenVars, nullptr};
        }

        AstVar* const retVarp = VN_AS(randomizeFuncp->fvarp(), Var);
        // Class-level size constraints (which resize via
        // __Vresize_constrained_arrays) or an inline .size() constraint require
        // a second solver pass: element constraints only apply, and solved
        // element values are only written back, for tables registered after the
        // resize.  Mirror the randomize() two-pass scheme: solve sizes, resize,
        // rebuild constraints, pin sizes, then solve again.
        AstTask* const resizeAllTaskp
            = VN_AS(m_memberMap.findMember(classp, "__Vresize_constrained_arrays"), Task);
        const bool needsSizePhase = resizeAllTaskp || inlineResizeStmtsp;

        const auto makeSolverCallp = [&]() {
            AstCExpr* const callp = new AstCExpr{nodep->fileline()};
            callp->dtypeSetBit();
            callp->add(new AstVarRef{nodep->fileline(), localGenp, VAccess::READWRITE});
            callp->add(".next(");
            if (receiverp) {
                // The RNG is an intrinsic C++ member emitted on the randomized class.
                callp->add(new AstVarRef{nodep->fileline(), receiverp, VAccess::READ});
                callp->add("->__Vm_rng");
            } else {
                callp->add("__Vm_rng");
            }
            callp->add(")");
            return callp;
        };

        if (!needsSizePhase) {
            // Call the solver and set return value
            randomizeFuncp->addStmtsp(new AstAssign{
                nodep->fileline(), new AstVarRef{nodep->fileline(), retVarp, VAccess::WRITE},
                new AstAnd{nodep->fileline(), basicRandomizeFuncCallp, makeSolverCallp()}});
        } else {
            FileLine* const fl = nodep->fileline();
            // Move the inline-constraint setup statements into the loop so the
            // second pass re-applies them against the resized arrays
            AstNode* const withSetupStmtsp
                = withSetupAnchorp ? withSetupAnchorp->nextp() : randomizeFuncp->stmtsp();
            if (withSetupStmtsp) withSetupStmtsp->unlinkFrBackWithNext();

            AstNodeDType* const bitDtp = classp->findBasicDType(VBasicDTypeKwd::BIT);
            AstVar* const passVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vpass",
                                                classp->findBasicDType(VBasicDTypeKwd::INT)};
            passVarp->funcLocal(true);
            AstVar* const sizeOkVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vsize_ok", bitDtp};
            sizeOkVarp->funcLocal(true);
            AstVar* const finalOkVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vfinal_ok", bitDtp};
            finalOkVarp->funcLocal(true);
            AstVar* const basicOkVarp = new AstVar{fl, VVarType::BLOCKTEMP, "__Vbasic_ok", bitDtp};
            basicOkVarp->funcLocal(true);
            randomizeFuncp->addStmtsp(passVarp);
            randomizeFuncp->addStmtsp(sizeOkVarp);
            randomizeFuncp->addStmtsp(finalOkVarp);
            randomizeFuncp->addStmtsp(basicOkVarp);
            randomizeFuncp->addStmtsp(new AstAssign{
                fl, new AstVarRef{fl, passVarp, VAccess::WRITE}, new AstConst{fl, 0}});
            randomizeFuncp->addStmtsp(new AstAssign{fl,
                                                    new AstVarRef{fl, sizeOkVarp, VAccess::WRITE},
                                                    new AstConst{fl, AstConst::BitFalse{}}});
            randomizeFuncp->addStmtsp(new AstAssign{fl,
                                                    new AstVarRef{fl, finalOkVarp, VAccess::WRITE},
                                                    new AstConst{fl, AstConst::BitFalse{}}});
            randomizeFuncp->addStmtsp(new AstAssign{fl,
                                                    new AstVarRef{fl, basicOkVarp, VAccess::WRITE},
                                                    new AstConst{fl, AstConst::BitFalse{}}});

            // while (pass < 2 && (pass == 0 || size_ok))
            AstLoop* const loopp = new AstLoop{fl};
            loopp->addStmtsp(new AstLoopTest{
                fl, loopp,
                new AstAnd{
                    fl,
                    new AstLt{fl, new AstVarRef{fl, passVarp, VAccess::READ}, new AstConst{fl, 2}},
                    new AstOr{fl,
                              new AstEq{fl, new AstVarRef{fl, passVarp, VAccess::READ},
                                        new AstConst{fl, 0}},
                              new AstVarRef{fl, sizeOkVarp, VAccess::READ}}}});

            // Second pass: rebuild constraints against the resized arrays
            AstIf* const rebuildIfp
                = new AstIf{fl, new AstVarRef{fl, passVarp, VAccess::READ}, nullptr, nullptr};
            if (classGenp) {
                rebuildIfp->addThensp(implementConstraintsClear(fl, classGenp));
                AstTask* const setupAllTaskp = getCreateConstraintSetupFunc(classp);
                rebuildIfp->addThensp((new AstTaskRef{fl, setupAllTaskp})->makeStmt());
                rebuildIfp->addThensp(
                    new AstAssign{fl, new AstVarRef{fl, localGenp, VAccess::WRITE},
                                  new AstVarRef{fl, VN_AS(classGenp->user2p(), NodeModule),
                                                classGenp, VAccess::READ}});
            } else {
                AstCMethodHard* const clearp
                    = new AstCMethodHard{fl, new AstVarRef{fl, localGenp, VAccess::READWRITE},
                                         VCMethod::RANDOMIZER_CLEARCONSTRAINTS};
                clearp->dtypeSetVoid();
                rebuildIfp->addThensp(clearp->makeStmt());
            }
            loopp->addStmtsp(rebuildIfp);

            // Inline constraint setup (re-executed in the second pass so
            // element registrations and foreach loops observe the new sizes)
            if (withSetupStmtsp) loopp->addStmtsp(withSetupStmtsp);

            // Pin the sizes solved in the first pass so the second pass keeps
            // them fixed.  Covers arrays resized by class-level resizers and
            // by the inline .size() handling above.
            std::map<AstVar*, std::pair<std::string, AstNodeExpr*>> sizePins = inlineSizePins;
            classp->foreachMember([&](AstClass*, AstVar* memberVarp) {
                if (!memberVarp->rand().isRandomizable() || sizePins.count(memberVarp)) return;
                AstVar* const sizeVarp = VN_CAST(memberVarp->user4p(), Var);
                if (!sizeVarp) return;
                // sizeVarp may live in a base class when the constrained array
                // is inherited; route the VarRef through its declaring class
                // so V3Scope can resolve it.
                AstVarRef* const sizeVarRefp = new AstVarRef{fl, sizeVarp, VAccess::READ};
                sizeVarRefp->classOrPackagep(VN_AS(sizeVarp->user2p(), NodeModule));
                sizePins.emplace(memberVarp, std::make_pair(sizeVarp->name(), sizeVarRefp));
            });
            AstNode* pinStmtsp = nullptr;
            for (const auto& pair : sizePins) {
                AstVar* const sizeVarp = VN_CAST(pair.first->user4p(), Var);
                AstCMethodHard* const pinp
                    = new AstCMethodHard{fl, new AstVarRef{fl, localGenp, VAccess::READWRITE},
                                         VCMethod::RANDOMIZER_PIN_VAR};
                pinp->dtypeSetVoid();
                AstCExpr* const namep
                    = new AstCExpr{fl, AstCExpr::Pure{}, "\"" + pair.second.first + "\""};
                namep->dtypeSetUInt32();
                pinp->addPinsp(namep);
                pinp->addPinsp(new AstConst{fl, AstConst::Unsized64{},
                                            static_cast<uint64_t>(sizeVarp->width())});
                pinp->addPinsp(pair.second.second);
                pinStmtsp = AstNode::addNext(pinStmtsp, pinp->makeStmt());
            }
            if (pinStmtsp) {
                loopp->addStmtsp(
                    new AstIf{fl, new AstVarRef{fl, passVarp, VAccess::READ}, pinStmtsp, nullptr});
            }

            // Solve: the first pass determines sizes, the second element values
            loopp->addStmtsp(
                new AstIf{fl, new AstVarRef{fl, passVarp, VAccess::READ},
                          new AstAssign{fl, new AstVarRef{fl, finalOkVarp, VAccess::WRITE},
                                        makeSolverCallp()},
                          new AstAssign{fl, new AstVarRef{fl, sizeOkVarp, VAccess::WRITE},
                                        makeSolverCallp()}});

            // Resize after the first pass and refresh element tables, guarded
            // by success, mirroring the class-level if(__Vsize_ok) pattern
            AstNode* resizeStmtsp = nullptr;
            if (resizeAllTaskp) {
                resizeStmtsp = (new AstTaskRef{fl, resizeAllTaskp})->makeStmt();
            }
            if (inlineResizeStmtsp) {
                resizeStmtsp = AstNode::addNext(resizeStmtsp, inlineResizeStmtsp);
            }
            if (classGenp) {
                if (AstNode* const refreshp = cloneWriteVarCalls()) {
                    resizeStmtsp = AstNode::addNext(resizeStmtsp, refreshp);
                }
            }
            // Basic-randomize after the resize so elements grown by it get
            // random values; the second solver pass then overrides the
            // solver-registered elements.  Solver-owned (user3) members are
            // skipped by __VBasicRand, and size variables are non-rand.
            resizeStmtsp = AstNode::addNext(
                resizeStmtsp, new AstAssign{fl, new AstVarRef{fl, basicOkVarp, VAccess::WRITE},
                                            basicRandomizeFuncCallp});
            loopp->addStmtsp(
                new AstIf{fl,
                          new AstAnd{fl,
                                     new AstEq{fl, new AstVarRef{fl, passVarp, VAccess::READ},
                                               new AstConst{fl, 0}},
                                     new AstVarRef{fl, sizeOkVarp, VAccess::READ}},
                          resizeStmtsp, nullptr});

            loopp->addStmtsp(new AstAssign{
                fl, new AstVarRef{fl, passVarp, VAccess::WRITE},
                new AstAdd{fl, new AstConst{fl, 1}, new AstVarRef{fl, passVarp, VAccess::READ}}});
            randomizeFuncp->addStmtsp(loopp);

            randomizeFuncp->addStmtsp(new AstAssign{
                fl, new AstVarRef{fl, retVarp, VAccess::WRITE},
                new AstAnd{fl, new AstVarRef{fl, basicOkVarp, VAccess::READ},
                           new AstAnd{fl, new AstVarRef{fl, sizeOkVarp, VAccess::READ},
                                      new AstVarRef{fl, finalOkVarp, VAccess::READ}}}});
        }

        AstNode* const beforePostp = randomizeFuncp->stmtsp()->lastp();
        m_checkpointFunctions.push_back({classp, randomizeFuncp, afterPrep, beforePostp, retVarp});
        // Call nested post_randomize on rand class-type members (IEEE 18.4.1)
        if (classHasRandClassMembers(classp)) {
            AstTask* const postTaskp = getCreateNestedCallbackTask(classp, "post");
            if (!postTaskp->stmtsp()) {
                populateNestedCallbackTask(postTaskp, classp, "post_randomize");
            }
            randomizeFuncp->addStmtsp((new AstTaskRef{nodep->fileline(), postTaskp})->makeStmt());
        }

        if (prePostWrap.second) {
            addVirtualPrePostCall(randomizeFuncp, classp, "post_randomize");
        } else {
            addPrePostCall(classp, randomizeFuncp, "post_randomize");
        }
        guardPostCallbacks(beforePostp, retVarp);

        // Replace the node with a call to that function
        nodep->name(randomizeFuncp->name());
        nodep->addArgsp(captured.getArgs());
        nodep->taskp(randomizeFuncp);
        nodep->dtypeFrom(randomizeFuncp->dtypep());
        nodep->classOrPackagep(classp);
        UINFO(9, "Added `%s` randomization procedure");
        wrapRandomizeCallWithNullGuard(nodep);
        if (consumerFunction) {
            AstMethodCall* const methodp = VN_AS(nodep, MethodCall);
            AstNodeExpr* const fromp = methodp->fromp()->unlinkFrBack();
            AstArg* const argsp
                = methodp->argsp() ? methodp->argsp()->unlinkFrBackWithNext() : nullptr;
            AstFuncRef* const callp = new AstFuncRef{nodep->fileline(), randomizeFuncp,
                                                     new AstArg{nodep->fileline(), "", fromp}};
            callp->addArgsp(argsp);
            callp->classOrPackagep(m_modp);
            callp->dtypeFrom(nodep);
            methodp->replaceWith(callp);
            VL_DO_DANGLING(pushDeletep(methodp), methodp);
        }
        VL_DO_DANGLING(withp->deleteTree(), withp);
    }
    void visit(AstConstraint* nodep) override {
        VL_RESTORER(m_constraintp);
        m_constraintp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstCMethodHard* nodep) override {
        iterateChildren(nodep);
        FileLine* const fl = nodep->fileline();
        if (m_constraintp && nodep->fromp()->user1()
            && (nodep->method() == VCMethod::ASSOC_SIZE
                || nodep->method() == VCMethod::DYN_SIZE)) {
            AstClass* const classp = VN_AS(m_modp, Class);
            AstVarRef* const queueVarRefp = VN_CAST(nodep->fromp(), VarRef);
            if (!queueVarRefp) {
                // Warning from ConstraintExprVisitor will be thrown
                return;
            }
            AstVar* const queueVarp = queueVarRefp->varp();
            bool wasCreated = false;
            AstClass* const ownerClassp = VN_AS(queueVarp->user2p(), Class);
            AstVar* const sizeVarp = createOrGetSizeVar(ownerClassp, queueVarp, fl,
                                                        nodep->findIntDType(), wasCreated);
            const bool firstSizeUse
                = m_constraintSizeArrays[m_constraintp].insert(queueVarp).second;
            if (firstSizeUse) {
                AstTask* setupTaskp = VN_CAST(m_constraintp->user2p(), Task);
                if (!setupTaskp) {
                    setupTaskp = newSetupConstraintTask(classp, m_constraintp->name());
                    m_constraintp->user2p(setupTaskp);
                }
                // pre_randomize may resize the array before disabling its mode. Capture that
                // current size before formatting constraints or registering solver variables.
                setupTaskp->addStmtsp(
                    newSizeStateSync(fl, new AstVarRef{fl, ownerClassp, sizeVarp, VAccess::WRITE},
                                     nodep->fromp()->cloneTree(false)));
                // Associative arrays have no resize(); only generate resize
                // for dynamic arrays and queues
                if (!VN_IS(queueVarp->dtypep()->skipRefp(), AssocArrayDType)) {
                    AstTask* resizerTaskp = VN_AS(m_constraintp->user3p(), Task);
                    if (!resizerTaskp) {
                        resizerTaskp
                            = newResizeConstrainedArrayTask(classp, m_constraintp->name());
                        m_constraintp->user3p(resizerTaskp);
                    }
                    AstCMethodHard* const resizep = new AstCMethodHard{
                        fl, nodep->fromp()->unlinkFrBack(), VCMethod::DYN_RESIZE,
                        new AstVarRef{fl, ownerClassp, sizeVarp, VAccess::READ}};
                    resizep->dtypep(nodep->findVoidDType());
                    resizerTaskp->addStmtsp(new AstStmtExpr{fl, resizep});
                }

                // Since size variable is signed int, we need additional constraint
                // to make sure it is always >= 0.
                m_constraintp->addItemsp(createSizeGteZeroConstraint(fl, sizeVarp));
            }
            AstVarRef* const sizeVarRefp = new AstVarRef{fl, ownerClassp, sizeVarp, VAccess::READ};
            sizeVarRefp->user1(true);
            nodep->replaceWith(sizeVarRefp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
        }
    }
    void visit(AstNodeStmt* nodep) override {
        VL_RESTORER(m_stmtp);
        m_stmtp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit RandomizeVisitor(AstNetlist* nodep)
        : m_inlineUniqueNames{"__Vrandwith"} {
        createRandomizeClassVars(nodep);
        // Flag local constraint leaves as solver-owned so __VBasicRand skips them.
        // Runs before any class is lowered. Only a randomized class counts, and
        // only a leaf owned by the constraint's own class: a leaf reached through
        // a global constraint stays basic-randomized so a standalone randomize()
        // of its type still randomizes it (issue #7833); a class-typed sub-object
        // is skipped so its own members are still basic-randomized.
        nodep->foreach([&](AstClass* const classp) {
            if (!classp->user1()) return;
            classp->foreachMember([&](AstClass* const ownerClassp, AstConstraint* const constrp) {
                constrp->foreach([&](AstMemberSel* const memberSelp) {
                    AstVar* const varp = memberSelp->varp();
                    if (VN_IS(varp->dtypep()->skipRefp(), ClassRefDType)) return;
                    if (VN_AS(varp->user2p(), NodeModule) != ownerClassp) return;
                    if (!varp->user3()) varp->user3(true);
                });
            });
        });

        iterate(nodep);
        implementCheckpoints(nodep);
        for (const ConsumerFunction& function : m_consumerFunctions) {
            RandomizeReceiverVisitor{function.classp, function.funcp, function.receiverp,
                                     m_nestedRandomizeCalls};
        }
        // Only compiler-generated child calls share the parent's callback phase.
        // A user's randomize() inside pre_randomize() remains an independent call.
        nodep->foreach([&](AstNodeFTaskRef* const callp) {
            if (!m_nestedRandomizeArgs.count(callp->taskp())) return;
            callp->name("__Vrandomize");
            callp->addArgsp(new AstArg{
                callp->fileline(), "",
                new AstConst{callp->fileline(), AstConst::WidthedValue{}, 1,
                             static_cast<uint32_t>(m_nestedRandomizeCalls.count(callp))}});
        });
        for (const auto& entry : m_nestedRandomizeArgs) entry.first->name("__Vrandomize");
        nodep->foreach([&](AstConstraint* constrp) {
            VL_DO_DANGLING(pushDeletep(constrp->unlinkFrBack()), constrp);
        });
    }
    ~RandomizeVisitor() override = default;
};

//######################################################################
// Randomize method class functions

void V3Randomize::randomizeNetlist(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    {
        const RandomizeMarkVisitor markVisitor{nodep};
        const RandomizeVisitor randomizeVisitor{nodep};
    }
    V3Global::dumpCheckGlobalTree("randomize", 0, dumpTreeEitherLevel() >= 3);
}

AstFunc* V3Randomize::newRandomizeFunc(VMemberMap& memberMap, AstClass* nodep,
                                       const std::string& name, bool allowVirtual,
                                       bool childDType) {
    AstFunc* funcp = VN_AS(memberMap.findMember(nodep, name), Func);
    if (!funcp) {
        v3Global.useRandomizeMethods(true);
        AstNodeDType* const dtypep
            = childDType
                  ? new AstBasicDType{nodep->fileline(), VBasicDTypeKwd::INT}
                  : nodep->findBitDType(32, 32, VSigning::SIGNED);  // IEEE says int return of 0/1
        AstVar* const fvarp = childDType
                                  ? new AstVar{nodep->fileline(), VVarType::MEMBER, name,
                                               VFlagChildDType{}, dtypep}
                                  : new AstVar{nodep->fileline(), VVarType::MEMBER, name, dtypep};
        fvarp->fileline()->warnOff(V3ErrorCode::NORETURN, true);
        fvarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        fvarp->funcLocal(true);
        fvarp->funcReturn(true);
        fvarp->direction(VDirection::OUTPUT);
        nodep->addMembersp(funcp);
        // An explicit call can create this placeholder before coverage runs. Its synthetic
        // declaration is not a user procedure and must not add a class-declaration coverpoint.
        FileLine* const fl = new FileLine{nodep->fileline()};
        fl->coverageOn(false);
        funcp = new AstFunc{fl, name, nullptr, fvarp};
        if (!childDType) funcp->dtypep(dtypep);
        funcp->classMethod(true);
        // A reusable class can acquire derived consumers after its library is compiled.
        const bool reusableLibrary
            = v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(nodep);
        funcp->isVirtual(allowVirtual && (nodep->isExtended() || reusableLibrary));
        nodep->addMembersp(funcp);
        memberMap.insert(nodep, funcp);
    }
    return funcp;
}

AstFunc* V3Randomize::newRandomizeStdFunc(AstNodeModule* nodep, const std::string& name) {
    AstFunc* funcp = nullptr;
    v3Global.useRandomizeMethods(true);
    AstNodeDType* const dtypep = nodep->findBitDType(32, 32, VSigning::SIGNED);
    AstVar* const fvarp = new AstVar{nodep->fileline(), VVarType::MEMBER, name, dtypep};
    fvarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
    fvarp->funcLocal(true);
    fvarp->funcReturn(true);
    fvarp->direction(VDirection::OUTPUT);
    funcp = new AstFunc{nodep->fileline(), name, nullptr, fvarp};
    funcp->dtypep(dtypep);
    if (VN_IS(nodep, Class)) {
        funcp->classMethod(true);
    } else {
        funcp->classMethod(true);
        funcp->isStatic(true);
    }
    nodep->addStmtsp(funcp);
    return funcp;
}

AstFunc* V3Randomize::newSRandomFunc(VMemberMap& memberMap, AstClass* nodep) {
    AstClass* const basep = nodep->baseMostClassp();
    AstFunc* funcp = VN_AS(memberMap.findMember(basep, "srandom"), Func);
    if (!funcp) {
        v3Global.useRandomizeMethods(true);
        AstNodeDType* const dtypep
            = basep->findBitDType(32, 32, VSigning::SIGNED);  // IEEE says argument 0/1
        AstVar* const ivarp = new AstVar{basep->fileline(), VVarType::MEMBER, "seed", dtypep};
        ivarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        ivarp->funcLocal(true);
        ivarp->direction(VDirection::INPUT);
        funcp = new AstFunc{basep->fileline(), "srandom", ivarp, nullptr};
        funcp->dtypep(basep->findVoidDType());
        funcp->classMethod(true);
        funcp->isVirtual(false);
        basep->addMembersp(funcp);
        memberMap.insert(nodep, funcp);
        // For std::process, seed the per-process RNG via m_process->srandom()
        // For regular classes, seed the per-object RNG via __Vm_rng
        if (basep->name() == "process") {
            funcp->addStmtsp(new AstCStmt{basep->fileline(), "m_process->srandom(seed);"});
        } else {
            funcp->addStmtsp(new AstCStmt{basep->fileline(), "__Vm_rng.srandom(seed);"});
            basep->needRNG(true);
        }
    }
    return funcp;
}
