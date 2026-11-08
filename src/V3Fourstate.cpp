// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Four-state logic handler
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
//
// - Evaluates logic types
//   `FourstateLogicTypePropagator` passes through a whole AST and marks logic types (uses user4
//   variable) for later use by `FourstateVisitor`.
//   This step is necessary since for now `V3With` treats two-state types and its four-state
//   counterparts almost interchangeably
//   The way `FourstateLogicTypePropagator` works is the same as standard expect.
//   E.g.:
//       (bit) = ((logic) & (bit))
//       ^~~~~    ^~~~~~~   ^~~~~
//       |        |         2-state expr
//       |        4-state expr
//       2-state expr
//
//       (logic) & (bit)
//       ^~~~~~~~~~~~~~~
//       4-state expr
//
//       So, it is turned into:
//       (bit) = bit'((logic) & logic'(bit))
//
//   But also, `FourstateLogicTypePropagator` tries to keep two-state logic wherever it is
//      possible - because it is faster. E.g.:
//        (bit) = ((bit) / (bit))
//        ^~~~~    ^~~~~   ^~~~~
//        |        |       2-state expr
//        |        2-state expr
//        2-state expr
//
//      ((bit) / (bit))
//      ^~~~~~~~~~~~~~~
//      4-state expr because dividing by 0 is a 'x
//
//      However, assuming that rhs is a const:
//        (bit) = ((bit) / (bit(7)))
//        ^~~~~    ^~~~~   ^~~~~
//        |        |       2-state expr
//        |        2-state expr
//        2-state expr
//
//      ((bit) / (bit(7)))
//      ^~~~~~~~~~~~~~~~~~
//      2-state expr because rhs for sure is non-zero known (non 'x/'z) value
//      and lhs is known as well
//
// - Splits four-state variables into two two-state variables which allows rest of Verilator
//   (almost) don't care about existence of four-state logic and handle only two-state logic. This
//   also implies that post V3Fourstate no new four-state variable/logic must not be created since
//   it won't be handled correctly anywhere.
//   E.g.:
//        logic a;
//        logic b;
//        logic c;
//        logic d;
//        d = a & (b | c);
//
//    Is turned into:
//        bit a;
//        bit a__Vxz;
//        bit b;
//        bit b__Vxz;
//        bit c;
//        bit c__Vxz;
//        bit d;
//        bit d__Vxz;
//        bit tmp0;
//        bit tmp1;
//        // Expression starts here
//        tmp0 = (((b__Vxz & c__Vxz) | (b__Vxz & ~c)) | (c__Vxz & ~b)); |> Lock of tmp0
//        tmp1 = ((b | c) | (b__Vxz | c__Vxz));                         |   |> Lock of tmp1
//        d = ((a | a__Vxz) & (tmp1 | tmp0));                           |   |
//        d__Vxz = (((a & tmp0) | (tmp1 & a__Vxz)) | (a__Vxz & tmp0));  |   |
//        // Whole expression ends here                                 Tmp variables are released
//
//     Note that every sub-expression gets its own temporary variable
//     unless it is trivial (e.g.: variable reference or const).
//     Worth noting is also the fact that temporary variables are released after the whole
//     expression end and they are reused later in different expressions - this reduce amount of
//     variables (this could be further optimized because right now variables are released at the
//     end of the whole expression and sometimes in complex expression some of them could be
//     released earlier - this is the same problem as with registers)
//
// - Handles wire conflicts
//   All AstAssignW are collected then if there is more than one assign to one target in the same
//   module a conflict resolution is made.  The target includes the hierarchical path, as interface
//   and module definitions share AstVar declarations between instances.
//   Conflict resolution is made by creating a balanced binary tree and then applying associative
//   and commutative operation (different for normal conflict resolution different for triand and
//   different for trior) which resolves the conflict.
//
//   Currently there are two things to have in mind when it comes to conflict resolution:
//    - all assignments are merged under one `always` and if those assignments used an AstVarXRef
//      then it is unsupported case right now
//    - Mentioned conflict resolving operations are composed from basic bitwise operations and
//      currently they are not creating subexpression and temporaries therefore, their complexity
//      is O(m^log(n)) (where m is count of copies (~2-3) and n is amount of subexpressions (equal
//      to ~2*(count of assignments in conflict))). However, usually there are only a few
//      assignments in conflicts so, even though the complexity is bad it is still useable.
//
//*************************************************************************
// TODOs:
//  - Rest of operators - not all operators are currently supported e.g.: powers
//  - Statements - cases etc.
//  - split assignW conflict resolution into multiple statements - see above
//  - four-states printing
//*************************************************************************

#include "V3PchAstNoMT.h"

#include "V3Fourstate.h"

#include "V3EmitCBase.h"
#include "V3LinkLValue.h"
#include "V3Stats.h"
#include "V3UniqueNames.h"
#include "V3Unknown.h"

#include <algorithm>
#include <functional>
#include <map>
#include <type_traits>
#include <utility>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

#define FOURSTATE_VALUE_SUFFIX ""  // Needs to be empty so C++ api won't change
#define FOURSTATE_XZ_SUFFIX "__Vxz"  // Suffix added to four-state complement variables

namespace {
static bool isFourstateContainerPopMethod(VCMethod method) {
    return method == VCMethod::ARRAY_POP_BACK || method == VCMethod::ARRAY_POP_FRONT
           || method == VCMethod::DYN_POP || method == VCMethod::DYN_POP_FRONT;
}

static bool isFourstateContainerPushMethod(VCMethod method) {
    return method == VCMethod::ARRAY_PUSH_BACK || method == VCMethod::ARRAY_PUSH_FRONT
           || method == VCMethod::DYN_PUSH || method == VCMethod::DYN_PUSH_FRONT;
}

static bool isFourstateContainerElementMethod(VCMethod method) {
    return method == VCMethod::ARRAY_AT || method == VCMethod::ARRAY_AT_BACK
           || method == VCMethod::ARRAY_AT_WRITE || method == VCMethod::DYN_AT_WRITE_APPEND
           || method == VCMethod::DYN_AT_WRITE_APPEND_BACK
           || isFourstateContainerPopMethod(method);
}

static bool isFourstateContainerSliceMethod(VCMethod method) {
    return method == VCMethod::DYN_SLICE || method == VCMethod::DYN_SLICE_BACK_BACK
           || method == VCMethod::DYN_SLICE_FRONT_BACK;
}

static bool isFourstateContainerSliceAssignMethod(VCMethod method) {
    return method == VCMethod::DYN_SLICE_ASSIGN
           || method == VCMethod::DYN_SLICE_ASSIGN_BACK_BACK
           || method == VCMethod::DYN_SLICE_ASSIGN_FRONT_BACK;
}

static bool isFourstateContainerMutationMethod(VCMethod method) {
    return isFourstateContainerPushMethod(method) || isFourstateContainerPopMethod(method)
           || isFourstateContainerSliceAssignMethod(method)
           || method == VCMethod::DYN_CLEAR || method == VCMethod::DYN_ERASE
           || method == VCMethod::DYN_INSERT || method == VCMethod::DYN_RENEW
           || method == VCMethod::DYN_RENEW_COPY || method == VCMethod::DYN_RESIZE
           || method == VCMethod::ASSOC_CLEAR || method == VCMethod::ASSOC_ERASE;
}

static bool isFourstateContainerFilterMethod(VCMethod method) {
    return method == VCMethod::ARRAY_FIND || method == VCMethod::ARRAY_FIND_FIRST
           || method == VCMethod::ARRAY_FIND_LAST || method == VCMethod::ARRAY_UNIQUE;
}

static bool isFourstateContainerFilterPredicateMethod(VCMethod method) {
    return isFourstateContainerFilterMethod(method) || method == VCMethod::ARRAY_FIND_INDEX
           || method == VCMethod::ARRAY_FIND_FIRST_INDEX
           || method == VCMethod::ARRAY_FIND_LAST_INDEX;
}

static VCMethod fourstateContainerFilterIndexMethod(VCMethod method) {
    if (method == VCMethod::ARRAY_FIND) return VCMethod::ARRAY_FIND_INDEX;
    if (method == VCMethod::ARRAY_FIND_FIRST) return VCMethod::ARRAY_FIND_FIRST_INDEX;
    if (method == VCMethod::ARRAY_FIND_LAST) return VCMethod::ARRAY_FIND_LAST_INDEX;
    if (method == VCMethod::ARRAY_UNIQUE) return VCMethod::ARRAY_UNIQUE_INDEX;
    UASSERT(false, "Expected a four-state container filter method");
    return VCMethod::ARRAY_FIND_INDEX;
}

struct FourstatePair final {
    AstNodeExpr* valuep;
    AstNodeExpr* xzp;
};
enum LogicType : char {
    UNINITIALIZED = 0,  // Logic type has not been evaluated
    TWO_STATE,  // Two-state expression
    TWO_STATE_HARD,  // Expression is guaranteed by user that it won't be a four-state (propagator
                     // may not change it)
    TWO_STATE_WITH_FOUR_STATE_IN_SUBTREE,  // Two-state expression with four-state expression in
                                           // its subtree - this is necessary since some AstNodes
                                           // (e.g.: AstCastWrap or AstSel) may contain four-state
                                           // expression as a child but itself be a two-state. When
                                           // this occurs we need to know that for the sake of
                                           // short-circuiting (because we use precalculation
                                           // statements we need to know that we cannot put them
                                           // before current expression unconditionally)
    FOUR_STATE,  // Four-state expression
};
static void setLogicType(AstNodeExpr* const exprp, const LogicType logic) {
    exprp->user4(static_cast<int>(logic));
}
static LogicType getLogicType(const AstNodeExpr* const exprp) {
    return static_cast<LogicType>(exprp->user4());
}
static bool isTwostateHard(const AstNodeExpr* const exprp) {
    return getLogicType(exprp) == TWO_STATE_HARD;
}
static void setTwostate(AstNodeExpr* const exprp, bool hard = true) {
    setLogicType(exprp, hard ? TWO_STATE_HARD : TWO_STATE);
}
static void setFourstate(AstNodeExpr* const exprp, bool fourstate = true,
                         bool fourstateInSubTree = false) {
    if (isTwostateHard(exprp)) return;
    setLogicType(exprp, fourstate ? FOUR_STATE
                                  : (fourstateInSubTree ? TWO_STATE_WITH_FOUR_STATE_IN_SUBTREE
                                                        : TWO_STATE));
}
static bool isFourstate(const AstNodeExpr* const exprp) {
    const LogicType logic = getLogicType(exprp);
    UASSERT_OBJ(logic != UNINITIALIZED, exprp,
                "Logic type of expression: " << exprp->typeName() << " is unevaluated");
    return logic == FOUR_STATE;
}

// V3Fourstate runs after widthing, so any comparison it creates must already have width-matched
// operands.  Array/select indices are unsigned for bounds checking; a signed negative index then
// becomes a large unsigned value and is correctly rejected as out of range.
static AstNodeExpr* newIndexOutOfRange(FileLine* const flp, const uint32_t maxIndex,
                                       AstNodeExpr* indexp) {
    const int compareWidth = std::max(indexp->width(), std::max(1, V3Number::log2b(maxIndex) + 1));
    if (indexp->width() < compareWidth) indexp = new AstExtend{flp, indexp, compareWidth};
    indexp->dtypeSetBitSized(compareWidth, VSigning::UNSIGNED);
    AstConst* const maxp = new AstConst{flp, AstConst::WidthedValue{}, compareWidth, maxIndex};
    maxp->dtypeSetBitSized(compareWidth, VSigning::UNSIGNED);
    return new AstLt{flp, maxp, indexp};
}
// Return true when the expression is two-state and has four-state expression in sub-tree
static bool hasFourstateInSubtree(const AstNodeExpr* const exprp) {
    return getLogicType(exprp) == TWO_STATE_WITH_FOUR_STATE_IN_SUBTREE;
}

// Trait checking whether instance of type T can be used as an reducer, for assign conflict
// resolution
template <typename T, typename = void>
struct ReducerTrait final : std::false_type {};
template <typename T>
struct ReducerTrait<
    T, std::enable_if_t<std::is_same<decltype(std::declval<T>()(std::declval<FourstatePair>(),
                                                                std::declval<FourstatePair>())),
                                     FourstatePair>::value>>
    final : std::true_type {};

static bool isStaticlyNGte(const V3Number& msb, const AstNodeExpr* const exprp) {
    FileLine* const flp = exprp->fileline();
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        return constp->num().isAnyXZ() || V3Number{flp, 1, 0}.opLt(msb, constp->num()).isNeqZero();
    }
    return false;
}
static bool needsSplitting(const AstNodeDType* const dtypep) {
    const AstNodeDType* const resolvedp = dtypep->skipRefp();
    if (const AstUnpackArrayDType* const arrayp = VN_CAST(resolvedp, UnpackArrayDType)) {
        return needsSplitting(arrayp->subDTypep());
    }
    if (const AstSampleQueueDType* const queuep = VN_CAST(resolvedp, SampleQueueDType)) {
        return needsSplitting(queuep->subDTypep());
    }
    if (const AstDynArrayDType* const arrayp = VN_CAST(resolvedp, DynArrayDType)) {
        return needsSplitting(arrayp->subDTypep());
    }
    if (const AstQueueDType* const arrayp = VN_CAST(resolvedp, QueueDType)) {
        return needsSplitting(arrayp->subDTypep());
    }
    if (const AstAssocArrayDType* const arrayp = VN_CAST(resolvedp, AssocArrayDType)) {
        return needsSplitting(arrayp->subDTypep());
    }
    return resolvedp->isIntegralOrPacked() && resolvedp->isFourstate();
}

static VBasicDTypeKwd fourstateLeafKeyword(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    if (const AstNodeArrayDType* const arrayp = VN_CAST(dtypep, NodeArrayDType)) {
        return fourstateLeafKeyword(arrayp->subDTypep());
    }
    if (const AstAssocArrayDType* const arrayp = VN_CAST(dtypep, AssocArrayDType)) {
        return fourstateLeafKeyword(arrayp->subDTypep());
    }
    if (const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType)) return basicp->keyword();
    // Packed aggregates have no single source keyword, but their A/B planes use the same
    // integral logic encoding for tracing and public-boundary metadata.
    return VBasicDTypeKwd::LOGIC;
}

// Select continuous assignments whose RHS is guaranteed to remain known whenever all of its
// four-state storage reads are known.  This is intentionally an explicit whitelist: accepting an
// unfamiliar expression here can silently bypass an operator that creates X/Z from known inputs.
// Build the two-state dtype of one A/B plane while preserving fixed unpacked dimensions.
// Packed leaves remain packed because arithmetic and bit selection still operate on one leaf;
// only the four-state storage representation changes.
static AstNodeDType* twoStatePlaneDType(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    AstNodeDType* resultp = nullptr;
    if (!needsSplitting(dtypep)) {
        // Strings, reals, handles, and already two-state integral types have no separate A/B
        // representation. Preserve their dtype so a guarded enum-name lookup, for example,
        // remains a string rather than being retyped as a packed integer.
        resultp = const_cast<AstNodeDType*>(dtypep);
    } else if (const AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
        resultp
            = new AstUnpackArrayDType{arrayp->fileline(), twoStatePlaneDType(arrayp->subDTypep()),
                                      arrayp->rangep()->cloneTreePure(false)};
    } else if (const AstSampleQueueDType* const queuep = VN_CAST(dtypep, SampleQueueDType)) {
        resultp
            = new AstSampleQueueDType{queuep->fileline(), twoStatePlaneDType(queuep->subDTypep())};
    } else if (const AstDynArrayDType* const arrayp = VN_CAST(dtypep, DynArrayDType)) {
        resultp
            = new AstDynArrayDType{arrayp->fileline(), twoStatePlaneDType(arrayp->subDTypep())};
    } else if (const AstQueueDType* const arrayp = VN_CAST(dtypep, QueueDType)) {
        resultp = new AstQueueDType{arrayp->fileline(), twoStatePlaneDType(arrayp->subDTypep()),
                                    arrayp->boundp() ? arrayp->boundp()->cloneTreePure(false)
                                                     : nullptr};
    } else if (const AstAssocArrayDType* const arrayp = VN_CAST(dtypep, AssocArrayDType)) {
        resultp = new AstAssocArrayDType{
            arrayp->fileline(), twoStatePlaneDType(arrayp->subDTypep()), arrayp->keyDTypep()};
    } else if (const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType);
               basicp && basicp->isRanged()) {
        resultp = new AstBasicDType{basicp->fileline(), VBasicDTypeKwd::BIT, basicp->numeric(),
                                    basicp->nrange(), basicp->widthMin()};
        v3Global.rootp()->typeTablep()->addTypesp(resultp);
    } else {
        resultp = v3Global.rootp()->findBitDType(dtypep->width(), dtypep->widthMin(),
                                                 dtypep->numeric());
    }
    if (resultp != dtypep && !VN_IS(resultp, BasicDType)) {
        v3Global.rootp()->typeTablep()->addTypesp(resultp);
    }
    return resultp;
}

static AstNodeExpr* selectFixedUnpackedElement(const AstNodeExpr* const exprp, const int index) {
    if (const AstInitArray* const initp = VN_CAST(exprp, InitArray)) {
        AstNodeExpr* const elementp = initp->getIndexDefaultedValuep(index);
        UASSERT_OBJ(elementp, exprp, "Missing fixed-unpacked initializer element");
        return elementp->cloneTreePure(false);
    }
    return new AstArraySel{exprp->fileline(),
                           const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false), index};
}

template <typename T_LeafBuilder, typename T_Reducer>
static AstNodeExpr*
buildFixedUnpackedPair(const AstNodeExpr* const lhsp, const AstNodeExpr* const rhsp,
                       const T_LeafBuilder& leafBuilder, const T_Reducer& reducer) {
    const AstUnpackArrayDType* const lhsDTypep
        = VN_CAST(lhsp->dtypep()->skipRefp(), UnpackArrayDType);
    if (!lhsDTypep) return leafBuilder(lhsp, rhsp);
    const AstUnpackArrayDType* const rhsDTypep
        = VN_AS(rhsp->dtypep()->skipRefp(), UnpackArrayDType);
    UASSERT_OBJ(lhsDTypep->elementsConst() == rhsDTypep->elementsConst(), lhsp,
                "Mismatched fixed-unpacked operands after width checking");
    AstNodeExpr* resultp = nullptr;
    for (int index = 0; index < lhsDTypep->elementsConst(); ++index) {
        AstNodeExpr* const lhsElementp = selectFixedUnpackedElement(lhsp, index);
        AstNodeExpr* const rhsElementp = selectFixedUnpackedElement(rhsp, index);
        AstNodeExpr* const elementp
            = buildFixedUnpackedPair(lhsElementp, rhsElementp, leafBuilder, reducer);
        resultp = resultp ? reducer(resultp, elementp) : elementp;
    }
    UASSERT_OBJ(resultp, lhsp, "Empty fixed-unpacked array operation");
    return resultp;
}

template <typename T_LeafBuilder, typename T_Reducer>
static AstNodeExpr*
buildFixedUnpackedQuad(const AstNodeExpr* const firstp, const AstNodeExpr* const secondp,
                       const AstNodeExpr* const thirdp, const AstNodeExpr* const fourthp,
                       const T_LeafBuilder& leafBuilder, const T_Reducer& reducer) {
    const AstUnpackArrayDType* const dtypep
        = VN_CAST(firstp->dtypep()->skipRefp(), UnpackArrayDType);
    if (!dtypep) return leafBuilder(firstp, secondp, thirdp, fourthp);
    AstNodeExpr* resultp = nullptr;
    for (int index = 0; index < dtypep->elementsConst(); ++index) {
        AstNodeExpr* const elementp = buildFixedUnpackedQuad(
            selectFixedUnpackedElement(firstp, index), selectFixedUnpackedElement(secondp, index),
            selectFixedUnpackedElement(thirdp, index), selectFixedUnpackedElement(fourthp, index),
            leafBuilder, reducer);
        resultp = resultp ? reducer(resultp, elementp) : elementp;
    }
    UASSERT_OBJ(resultp, firstp, "Empty fixed-unpacked array operation");
    return resultp;
}

template <typename T_LeafBuilder, typename T_Reducer>
static AstNodeExpr*
buildFixedUnpackedTriple(const AstNodeExpr* const firstp, const AstNodeExpr* const secondp,
                         const AstNodeExpr* const thirdp, const T_LeafBuilder& leafBuilder,
                         const T_Reducer& reducer) {
    const AstUnpackArrayDType* const dtypep
        = VN_CAST(firstp->dtypep()->skipRefp(), UnpackArrayDType);
    if (!dtypep) return leafBuilder(firstp, secondp, thirdp);
    AstNodeExpr* resultp = nullptr;
    for (int index = 0; index < dtypep->elementsConst(); ++index) {
        AstNodeExpr* const elementp = buildFixedUnpackedTriple(
            selectFixedUnpackedElement(firstp, index), selectFixedUnpackedElement(secondp, index),
            selectFixedUnpackedElement(thirdp, index), leafBuilder, reducer);
        resultp = resultp ? reducer(resultp, elementp) : elementp;
    }
    UASSERT_OBJ(resultp, firstp, "Empty fixed-unpacked array operation");
    return resultp;
}

class FTaskPortsHelper final {
    std::vector<AstVar*>
        m_currentFTaskRefPortps;  // Ports of FTask in order so we can connect AstArgs to them
    std::map<std::string, AstVar*>
        m_currentFTaskRefPortpsNamesToVarps;  // Ports names to their Vars so we can handle
                                              // named arguments

public:
    explicit FTaskPortsHelper(const AstNodeFTask* const ftaskp) {
        // TODO: Add caching
        UASSERT_OBJ(m_currentFTaskRefPortps.empty(), ftaskp,
                    "Tried to build a port map while another exists");
        UASSERT_OBJ(m_currentFTaskRefPortpsNamesToVarps.empty(), ftaskp,
                    "Tried to build a port map while another exists");
        for (AstNode* stmtp = ftaskp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (varp->direction().isAny()
                    && !(varp->fourstateComplementp() || varp->isFourstateComplement())) {
                    m_currentFTaskRefPortps.push_back(varp);
                    m_currentFTaskRefPortpsNamesToVarps[varp->name()] = varp;
                }
            }
        }
    }

    AstVar* getArgPortVar(const std::string& name, const size_t idx) const {
        return name.empty() ? m_currentFTaskRefPortps.at(idx)
                            : m_currentFTaskRefPortpsNamesToVarps.at(name);
    }
    AstVar* lastp() const {
        return m_currentFTaskRefPortps.empty() ? nullptr : m_currentFTaskRefPortps.back();
    }
};
}  // namespace

// Propagates the logic type (two or four-state) on AstNodeExpr
// Needed as V3Width not always gives a correct logic type
class FourstateLogicTypePropagator final : public VNVisitor {
    bool m_fourstateInSubtree
        = false;  // Whether a four-state expression is present in a sub-tree of an expression
    const AstWith* const m_fourstateWithp;

    void iterateChildrenSeparately(AstNode* const nodep) {
        auto foreach = [this](AstNode* nodep) {
            bool fourstateInSubtree = false;
            for (; nodep; nodep = nodep->nextp()) {
                m_fourstateInSubtree = false;
                iterate(nodep);
                fourstateInSubtree |= m_fourstateInSubtree;
            }
            return fourstateInSubtree;
        };
        // Cast to char so, there is no warnings
        m_fourstateInSubtree = static_cast<bool>(static_cast<char>(foreach(nodep->op1p()))
                                                 | static_cast<char>(foreach(nodep->op2p()))
                                                 | static_cast<char>(foreach(nodep->op3p()))
                                                 | static_cast<char>(foreach(nodep->op4p())));
    }

    // VISITORS
    void visit(AstConst* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, nodep->num().isAnyXZ(), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstNodeVarRef* const nodep) override {
        // A genvar is an elaboration-time integer. Some hierarchical references retain the
        // AstVarXRef after generate expansion, but it can never carry X/Z at runtime.
        setFourstate(nodep,
                     !nodep->varp()->isGenVar() && needsSplitting(nodep->varp()->dtypep()),
                     m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstNodeFTaskRef* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep,
                     nodep->taskp()->fvarp() && needsSplitting(nodep->taskp()->fvarp()->dtypep()),
                     m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstNodeUniop* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->lhsp()), m_fourstateInSubtree);
    }
    void visit(AstCastWrap* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstNodeBiop* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->lhsp()) || isFourstate(nodep->rhsp()),
                     m_fourstateInSubtree);
    }
    void visit(AstPow* const nodep) override { visit(static_cast<AstNodeBiop*>(nodep)); }
    void visit(AstPowSS* const nodep) override { visit(static_cast<AstNodeBiop*>(nodep)); }
    void visit(AstPowSU* const nodep) override { visit(static_cast<AstNodeBiop*>(nodep)); }
    void visit(AstPowUS* const nodep) override { visit(static_cast<AstNodeBiop*>(nodep)); }
    void visit(AstEqCase* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstNeqCase* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstDiv* nodep) override {
        iterateChildrenSeparately(nodep);
        if (AstConst* const constp = VN_CAST(nodep->rhsp(), Const)) {
            setFourstate(nodep,
                         isFourstate(nodep->lhsp()) || constp->num().isEqZero()
                             || constp->num().isAnyXZ(),
                         m_fourstateInSubtree);
        } else {
            setFourstate(nodep, true, m_fourstateInSubtree);
        }
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstNodeTriop* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep,
                     isFourstate(nodep->lhsp()) || isFourstate(nodep->rhsp())
                         || isFourstate(nodep->thsp()),
                     m_fourstateInSubtree);
    }
    void visit(AstCond* const nodep) override {
        iterateChildrenSeparately(nodep);
        // An unknown integral condition merges the branches bitwise and can create X
        // even when both branch expressions are two-state (for example $onehot).
        setFourstate(nodep,
                     isFourstate(nodep->thenp()) || isFourstate(nodep->elsep())
                         || (isFourstate(nodep->condp())
                             && nodep->dtypep()->skipRefp()->isIntegralOrPacked()),
                     m_fourstateInSubtree);
    }
    void visit(AstCReset* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstSFormatArg* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->exprp()), m_fourstateInSubtree);
    }
    void visit(AstSampled* const nodep) override {
        iterateChildrenSeparately(nodep);
        const AstNodeExpr* const exprp = VN_CAST(nodep->exprp(), NodeExpr);
        setFourstate(nodep, exprp && isFourstate(exprp), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstStreamL* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->lhsp()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstStreamR* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->lhsp()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstSel* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->fromp()), m_fourstateInSubtree);
    }
    void visit(AstCExprUser* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstRedOr* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->lhsp()), m_fourstateInSubtree);
    }
    void visit(AstIsUnknown* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCountBits* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCountOnes* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstOneHot* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstOneHot0* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstTime* const nodep) override {
        iterateChildrenSeparately(nodep);
        // Time is actually a fourstate but we never put `x` or `z` there
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstBitsToRealD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstDivD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstIToRD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstISToRD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstLambdaArgRef* const nodep) override {
        if (m_fourstateWithp && !nodep->index()
            && nodep->name() == m_fourstateWithp->valueArgRefp()->name()) {
            // The normal propagation marks lambda arguments hard two-state because they have no
            // AstVar carrying the original container element type.  A filter over a split
            // container is the exception: the value argument denotes both the value and X/Z
            // planes, so override that earlier context-free classification.
            setLogicType(nodep, FOUR_STATE);
            m_fourstateInSubtree = true;
        } else {
            setTwostate(nodep);
        }
    }
    void visit(AstLtD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstNeqD* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstRToIRoundS* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstValuePlusArgs* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstTestPlusArgs* const nodep) override {
        iterateChildrenSeparately(nodep);
        // IEEE 1800-2023 20.11.1 specifies an integer return.  The result reports only whether
        // an argument matched, so it cannot carry X/Z even when surrounding expressions do.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstSystemF* const nodep) override {
        iterateChildrenSeparately(nodep);
        // IEEE 1800-2023 20.18.1 specifies an integer return status.  The command string may be
        // computed at runtime, but neither it nor the process exit status can carry X/Z.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCLog2* const nodep) override {
        iterateChildrenSeparately(nodep);
        // $clog2 has an integer result.  Widthing represents that result as two-state even when
        // a surrounding four-state integer context propagates into the node's dtype.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstFScanF* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstScopeName* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstClassOrPackageRef* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCExpr* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCvtPackString* const nodep) override {
        iterateChildrenSeparately(nodep);
        // A SystemVerilog string stores two-state bytes.  Its packed source is converted to the
        // normal two-state representation before the C++ string conversion.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstRand* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstRandRNG* const nodep) override {
        iterateChildrenSeparately(nodep);
        // The class-local RNG produces only 0/1 bits, even when its requested result dtype is
        // logic.  Assignment to a split four-state destination clears that destination's X/Z
        // plane through the normal assignment lowering.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstURandomRange* const nodep) override {
        iterateChildrenSeparately(nodep);
        // Like AstRandRNG, $urandom_range returns only 0/1 bits. Keeping it two-state avoids
        // manufacturing an X/Z plane and lets assignment lowering clear the destination plane.
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstMemberSel* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->varp()->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstArraySel* const nodep) override {
        iterateChildrenSeparately(nodep);
        // AstArraySel is structurally a binary operator, but the index does not determine the
        // logic type of the selected value.  In particular, selecting from a two-state array
        // with a four-state index still produces a two-state value (zero when the index is X/Z).
        // Widthing can give a full-width element selection the surrounding assignment's logic
        // dtype, so also require the actual array element type to be four-state. Conversely, an
        // explicit cast can make the result two-state while its source element remains logic.
        bool split = needsSplitting(nodep->dtypep());
        if (const AstNodeArrayDType* const arrayp
            = VN_CAST(nodep->fromp()->dtypep()->skipRefp(), NodeArrayDType)) {
            split = split && needsSplitting(arrayp->subDTypep());
        }
        setFourstate(nodep, split, m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstSliceSel* const nodep) override {
        iterateChildrenSeparately(nodep);
        // Slice bounds are constant and checked by widthing. The result carries the element
        // plane of the selected unpacked array, independent of the bound operands.
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstAssocSel* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstExprStmt* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->resultp()), m_fourstateInSubtree);
    }
    void visit(AstInitArray* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstConsAssoc* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstConsDynArray* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstConsQueue* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstSetAssoc* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, needsSplitting(nodep->dtypep()), m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstInsideRange* const nodep) override {
        // An InsideRange is a syntactic membership item, not an independently evaluated
        // integral expression.  The containing inside/case-inside node owns its comparison.
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstInside* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, m_fourstateInSubtree, m_fourstateInSubtree);
        m_fourstateInSubtree |= isFourstate(nodep);
    }
    void visit(AstSFormatF* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstToStringN* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstStructSel* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, isFourstate(nodep->fromp()), m_fourstateInSubtree);
    }
    void visit(AstFOpen* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstSScanF* const nodep) override {
        iterateChildrenSeparately(nodep);
        setFourstate(nodep, false, m_fourstateInSubtree);
    }
    void visit(AstCMethodHard* const nodep) override {
        iterateChildrenSeparately(nodep);
        const bool containerFourstate = nodep->fromp() && needsSplitting(nodep->fromp()->dtypep());
        const bool carriesFourstate = containerFourstate
                                      && (isFourstateContainerElementMethod(nodep->method())
                                          || isFourstateContainerSliceMethod(nodep->method())
                                          || isFourstateContainerMutationMethod(nodep->method())
                                          || isFourstateContainerFilterMethod(nodep->method()));
        setFourstate(nodep, carriesFourstate, m_fourstateInSubtree);
        m_fourstateInSubtree |= carriesFourstate;
    }
    void visit(AstFourstateExpr* const nodep) override {
        iterateChildrenSeparately(nodep);
        // The `false` is a lie but this visitor is here just for debug purposes so, after
        // FourstateVisitor we can check whether any four-state expression has not been handled.
        // This lie is safe since before V3Fourstate no AstFourstateExpr exists
        setFourstate(nodep, false, m_fourstateInSubtree);
    }

    // Generic Visitors
    void visit(AstNodeExpr* const nodep) override {
        iterateChildrenSeparately(nodep);
        if (AstBasicDType* const basicp = VN_CAST(nodep->dtypep()->skipRefOrNullp(), BasicDType)) {
            if (basicp->keyword().isIntNumeric() && needsSplitting(nodep->dtypep())) {
                nodep->v3warn(E_UNSUPPORTED, "Unsupported: Operator: " << nodep->typeName()
                                                                       << " with --fourstate");
            }
        }
        setFourstate(nodep, false, m_fourstateInSubtree);  // Set an arbitrary logic type
    }
    void visit(AstNode* nodep) override {
        VL_RESTORER(m_fourstateInSubtree);
        iterateChildrenSeparately(nodep);
    }

public:
    explicit FourstateLogicTypePropagator(AstNode* const nodep,
                                          const AstWith* const fourstateWithp = nullptr)
        : m_fourstateWithp{fourstateWithp} {
        iterate(nodep);
    }
    ~FourstateLogicTypePropagator() override = default;
};

// Splits AstVar of four-state type into two two-states
// Transforms four-state logic expressions into two-states
// Handles AssignW conflict resolution
class FourstateVisitor final : public VNVisitor {
    const VNUser1InUse m_user1InUse;
    const VNUser2InUse m_user2InUse;
    const VNUser3InUse m_user3InUse;
    const VNUser4InUse m_user4InUse;
    // Node status
    // AstVar::user1p           ->  AstVar*.        Where is value part of splitted variable - xz
    // AstNodeExpr::user1p      ->  AstNodeExpr*.   Expression evaluating value component
    // AstNodeExpr::user2p      ->  AstNodeExpr*.   Expression evaluating xz component
    // AstSel::user3            ->  bool.           Was processed
    // AstArraySel::user3       ->  bool.           Was processed as a two-state lvalue
    // AstNodeFTaskRef::user3   ->  bool.           Was processed
    // AstNodeExpr::user4       ->  LogicType.      Expression logic type (whether it is four
    //                                              or two state)

    // AstCond::user3 -> int. Cached branch safety: 0 unknown, 1 safe, 2 branch-local.

    static void setValuePartVarp(AstVar* const varp, AstVar* const valuep) {
        varp->user1p(valuep);
    }
    static AstVar* getValuePartVarp(AstVar* const varp) { return VN_AS(varp->user1p(), Var); }
    static void setSelpHandled(AstSel* const selp) { selp->user3(1); }
    static bool isSelpHandled(AstSel* const selp) { return selp->user3(); }
    static void setArraySelpHandled(AstArraySel* const selp) { selp->user3(1); }
    static bool isArraySelpHandled(AstArraySel* const selp) { return selp->user3(); }
    static void setFTaskRefHandled(AstNodeFTaskRef* const ftaskRefp) { ftaskRefp->user3(1); }
    static bool isFTaskRefHandled(AstNodeFTaskRef* const ftaskRefp) { return ftaskRefp->user3(); }
    static void setExprValuep(AstNodeExpr* const fourstateExprp, AstNode* const valuep) {
        fourstateExprp->user1p(valuep);
    }
    static AstNodeExpr* getExprValuep(const AstNodeExpr* const fourstateExprp) {
        return VN_AS(fourstateExprp->user1p(), NodeExpr);
    }
    static void setExprXZp(AstNodeExpr* const fourstateExprp, AstNode* const xzp) {
        fourstateExprp->user2p(xzp);
    }
    static AstNodeExpr* getExprXZp(const AstNodeExpr* const fourstateExprp) {
        return VN_AS(fourstateExprp->user2p(), NodeExpr);
    }
    static void castFourstateWarn(const AstNodeExpr* const exprp) {
        exprp->v3warn(CASTFOURSTATE, "Unsupported: Implicitly casting to two-state logic\n"
                                         << exprp->fileline()->warnMore()
                                         << "... Suggest cast to two-state logic explicitly");
    }

    V3UniqueNames m_tmpNames;  // Unique names generator for ordinary temporary variables
    V3UniqueNames m_libraryTmpNames;  // Project-independent library temporary names

    AstNode* m_currentTmpSpotp = nullptr;  // Node after which put AstVar* for temporary variable
    bool m_tmpFuncLocal
        = false;  // Whether temporary variables shall be created as function locals

    string tmpName(const AstNode* const nodep) {
        if (v3Global.opt.outputGroupsLibrary() > 0 && m_modp && EmitCUtil::modInLibrary(m_modp)) {
            return m_libraryTmpNames.getStable(nodep);
        }
        return m_tmpNames.get(nodep);
    }
    AstNodeStmt* m_currentStmtp = nullptr;  // Current statement
    AstNode** m_expressionPrecalculationpp
        = nullptr;  // Precalculations embedded in a repeatedly evaluated expression
    AstNodeModule* m_modp = nullptr;  // Current module
    AstNodeFTask* m_currentFTaskp = nullptr;  // Current function or task
    AstCMethodHard* m_filterPredicateMethodp = nullptr;  // Filter whose predicate is lowering
    bool m_deferAggregateDefault = false;  // Preserve method receiver and lvalue identity
    AstWith* m_filterPredicateWithp = nullptr;  // Lambda arguments for that predicate
    uint32_t m_assignWDriverId = 0;  // Identity shared by a continuous driver's A/B pair
    std::vector<AstVar*> m_varpsToRemove;  // Vars to unlink and remove in destructor

    std::vector<FTaskPortsHelper> m_ftaskPortHelpers;  // Cache of FTaskPortsHelpers
    std::unordered_map<const AstSel*, AstVar*>
        m_dynamicSelLsbTmpVarps;  // Dynamic select index shared by value and X/Z planes
    std::unordered_map<const AstArraySel*, AstVar*>
        m_dynamicArrayIndexTmpVarps;  // Dynamic array index shared by value and X/Z planes
    std::unordered_map<const AstArraySel*, AstNodeExpr*>
        m_arraySelInvalidps;  // Combined invalid condition along a fixed-array select chain
    std::unordered_map<const AstNodeExpr*, AstVar*>
        m_containerArgTmpVarps;  // Impure container argument shared by value and X/Z planes
    std::unordered_map<const AstCMethodHard*, AstVar*>
        m_containerFilterIndexTmpVarps;  // Selected indices shared by value and X/Z planes
    // array - whether numeric
    // map - width
    std::array<std::map<int, std::vector<AstVar*>>, 2>
        m_tmpUnusedVarps;  // Existing not in use temporary variables
    std::vector<AstVar*> m_tmpVarpsInUse;  // Temporary variables that are being currently used

    struct AssignWTarget final {
        struct Selection final {
            enum class Kind : uint8_t { PACKED, UNPACKED };

            Kind kind;
            int index;
            uint32_t width;

            bool operator<(const Selection& rhs) const {
                if (kind != rhs.kind) return kind < rhs.kind;
                if (index != rhs.index) return index < rhs.index;
                return width < rhs.width;
            }
        };

        const AstNodeModule* modp = nullptr;
        const AstVar* varp = nullptr;
        const AstVar* rootVarp = nullptr;
        bool hierarchical = false;
        string dotted;
        string inlinedDots;
        std::vector<Selection> selections;

        bool operator<(const AssignWTarget& rhs) const {
            if (modp != rhs.modp) { return std::less<const AstNodeModule*>{}(modp, rhs.modp); }
            if (varp != rhs.varp) return std::less<const AstVar*>{}(varp, rhs.varp);
            if (rootVarp != rhs.rootVarp) {
                return std::less<const AstVar*>{}(rootVarp, rhs.rootVarp);
            }
            if (hierarchical != rhs.hierarchical) return hierarchical < rhs.hierarchical;
            if (dotted != rhs.dotted) return dotted < rhs.dotted;
            if (inlinedDots != rhs.inlinedDots) return inlinedDots < rhs.inlinedDots;
            return selections < rhs.selections;
        }
    };

    // Continuous assignment target and pair of assignments <value, xz>
    using NetToAssignWps
        = std::map<AssignWTarget, std::vector<std::pair<AstAssignW*, AstAssignW*>>>;
    NetToAssignWps m_assignWToTrior;  // Map from variables to their AssignWs
    NetToAssignWps m_assignWToTriand;  // Map from variables to their AssignWs
    NetToAssignWps m_assignWToWire;  // Map from variables to their AssignWs

    struct ScopedDriverStats final {
        uint64_t disjointDrivers = 0;
        uint64_t disjointTargets = 0;
        uint64_t fallbackDrivers = 0;
        uint64_t fallbackTargets = 0;
        size_t maxFallbackDrivers = 0;
    };

    static FourstatePair triReducer(const FourstatePair& a, const FourstatePair& b) {
        FileLine* const flp = a.valuep->fileline();
        FourstatePair result;
        {
            // a.value | b.value
            result.valuep = new AstOr{flp, a.valuep, b.valuep};
        }
        {
            // (a.value & a.xz) | (b.value & b.xz) | (a.xz & b.xz)
            //   | ((a.value ^ b.value) & ~(a.xz | b.xz))
            //
            // The last term is a conflict between known 0 and known 1.  Expressing that case
            // directly avoids the two mirrored three-input product terms.
            result.xzp = new AstOr{
                flp,
                new AstOr{flp,
                          new AstOr{flp, new AstAnd{flp, a.valuep->cloneTree(false), a.xzp},
                                    new AstAnd{flp, b.valuep->cloneTree(false), b.xzp}},
                          new AstAnd{flp, a.xzp->cloneTree(false), b.xzp->cloneTree(false)}},
                new AstAnd{flp,
                           new AstXor{flp, a.valuep->cloneTree(false), b.valuep->cloneTree(false)},
                           new AstNot{flp, new AstOr{flp, a.xzp->cloneTree(false),
                                                     b.xzp->cloneTree(false)}}}};
        }
        return result;
    }
    static FourstatePair disjointPackedReducer(const FourstatePair& a, const FourstatePair& b) {
        FileLine* const flp = a.valuep->fileline();
        // A lifted packed-select driver is zero in its value plane and Z (B=1) in its
        // X/Z plane outside the selected range.  For non-overlapping ranges, OR therefore
        // combines the driven value bits while AND removes the other drivers' outside-Z mask.
        return {new AstOr{flp, a.valuep, b.valuep}, new AstAnd{flp, a.xzp, b.xzp}};
    }

    static bool
    packedDriverRangesDisjoint(const std::vector<std::pair<AstAssignW*, AstAssignW*>>& assignps) {
        using DriverRange = std::pair<uint64_t, uint64_t>;
        std::vector<DriverRange> ranges;
        ranges.reserve(assignps.size());
        for (const auto& assignp : assignps) {
            const uint32_t width = assignp.first->fourstateNetDriverWidth();
            if (!width) return false;
            const uint64_t begin = assignp.first->fourstateNetDriverLsb();
            ranges.emplace_back(begin, begin + width);
        }
        // With half-open ranges sorted by their start, any overlap also overlaps an adjacent
        // range.  This avoids quadratic pairwise checks on heavily split module ports.
        std::sort(ranges.begin(), ranges.end());
        for (size_t i = 1; i < ranges.size(); ++i) {
            if (ranges[i].first < ranges[i - 1].second) return false;
        }
        return true;
    }
    static FourstatePair triandReducer(const FourstatePair& a, const FourstatePair& b) {
        FileLine* const flp = a.valuep->fileline();
        FourstatePair result;
        {
            // (a.value & b.xz) | (b.value & a.xz) | (a.value & b.value)
            result.valuep = new AstOr{
                flp,
                new AstOr{flp, new AstAnd{flp, a.valuep, b.xzp}, new AstAnd{flp, b.valuep, a.xzp}},
                new AstAnd{flp, a.valuep->cloneTree(false), b.valuep->cloneTree(false)}};
        }
        {
            // (a.xz & b.xz) | (a.value & b.value & a.xz) | (a.value & b.value & b.xz)
            result.xzp = new AstOr{
                flp,
                new AstOr{flp, new AstAnd{flp, a.xzp->cloneTree(false), b.xzp->cloneTree(false)},
                          new AstAnd{flp,
                                     new AstAnd{flp, a.valuep->cloneTree(false),
                                                b.valuep->cloneTree(false)},
                                     a.xzp->cloneTree(false)}},
                new AstAnd{flp,
                           new AstAnd{flp, a.valuep->cloneTree(false), b.valuep->cloneTree(false)},
                           b.xzp->cloneTree(false)}};
        }
        return result;
    }
    static FourstatePair triorReducer(const FourstatePair& a, const FourstatePair& b) {
        FileLine* const flp = a.valuep->fileline();
        FourstatePair result;
        {
            // a.value | b.value
            result.valuep = new AstOr{flp, a.valuep, b.valuep};
        }
        {
            // (a.value | b.xz) & (b.value | a.xz) & (a.xz | ~a.value) & (b.xz | ~b.value)
            result.xzp
                = new AstAnd{flp,
                             new AstAnd{flp, new AstOr{flp, a.valuep->cloneTree(false), b.xzp},
                                        new AstOr{flp, b.valuep->cloneTree(false), a.xzp}},
                             new AstAnd{flp,
                                        new AstOr{flp, a.xzp->cloneTree(false),
                                                  new AstNot{flp, a.valuep->cloneTree(false)}},
                                        new AstOr{flp, b.xzp->cloneTree(false),
                                                  new AstNot{flp, b.valuep->cloneTree(false)}}}};
        }
        return result;
    }

    struct PackedDriver final {
        AstAssignW* valuep = nullptr;
        AstAssignW* xzp = nullptr;
        uint32_t lsb = 0;
        uint32_t width = 0;
        AstVarScope* valueDriverp = nullptr;
        AstVarScope* xzDriverp = nullptr;
    };

    static AstNodeVarRef* packedLhsBaseRefp(AstNodeExpr* exprp, uint32_t* const lsbp = nullptr,
                                             uint32_t* const widthp = nullptr,
                                             bool* const selectedp = nullptr) {
        uint32_t lsb = 0;
        const uint32_t width = static_cast<uint32_t>(exprp->width());
        bool selected = false;
        while (AstSel* const selp = VN_CAST(exprp, Sel)) {
            const AstConst* const constp = VN_CAST(selp->lsbp(), Const);
            if (!constp) return nullptr;
            lsb += constp->toUInt();
            selected = true;
            exprp = selp->fromp();
        }
        AstNodeVarRef* const refp = VN_CAST(exprp, NodeVarRef);
        if (!refp) return nullptr;
        if (lsbp) *lsbp = lsb;
        if (widthp) *widthp = width;
        if (selectedp) *selectedp = selected;
        return refp;
    }

    template <typename Reducer_T>
    static bool reduceScopedPackedAssignWs(
        const std::vector<std::pair<AstAssignW*, AstAssignW*>>& assignps, Reducer_T&& reducer,
        const bool strengthAware, uint32_t* const scopedDriverNump) {
        bool hasSelected = false;
        std::vector<PackedDriver> drivers;
        drivers.reserve(assignps.size());
        std::vector<uint32_t> boundaries;
        boundaries.reserve(assignps.size() * 2);

        AstNodeVarRef* valueBaseRefp = nullptr;
        AstNodeVarRef* xzBaseRefp = nullptr;
        for (const auto& assignp : assignps) {
            uint32_t valueLsb = 0;
            uint32_t valueWidth = 0;
            uint32_t xzLsb = 0;
            uint32_t xzWidth = 0;
            bool valueSelected = false;
            bool xzSelected = false;
            AstNodeVarRef* const currentValueBasep = packedLhsBaseRefp(
                assignp.first->lhsp(), &valueLsb, &valueWidth, &valueSelected);
            AstNodeVarRef* const currentXzBasep
                = packedLhsBaseRefp(assignp.second->lhsp(), &xzLsb, &xzWidth, &xzSelected);
            if (!currentValueBasep || !currentXzBasep) return false;
            UASSERT_OBJ(valueLsb == xzLsb && valueWidth == xzWidth, assignp.first,
                        "Four-state packed driver planes select different ranges");
            if (!valueSelected) {
                valueWidth = static_cast<uint32_t>(currentValueBasep->width());
                xzWidth = static_cast<uint32_t>(currentXzBasep->width());
            }
            UASSERT_OBJ(valueWidth == xzWidth, assignp.first,
                        "Four-state packed driver planes have different widths");
            hasSelected |= valueSelected || xzSelected;
            if (!valueBaseRefp) {
                valueBaseRefp = currentValueBasep;
                xzBaseRefp = currentXzBasep;
            }
            drivers.push_back(
                {assignp.first, assignp.second, valueLsb, valueWidth, nullptr, nullptr});
            boundaries.push_back(valueLsb);
            boundaries.push_back(valueLsb + valueWidth);
        }
        if (!hasSelected) return false;

        std::sort(boundaries.begin(), boundaries.end());
        boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
        bool overlaps = false;
        for (size_t i = 1; i < boundaries.size() && !overlaps; ++i) {
            const uint32_t begin = boundaries[i - 1];
            const uint32_t end = boundaries[i];
            unsigned active = 0;
            for (const PackedDriver& driver : drivers) {
                if (driver.lsb <= begin && driver.lsb + driver.width >= end) ++active;
            }
            overlaps = active > 1;
        }
        // Disjoint selected assignments update different storage bits and need no resolver.
        if (!overlaps) return true;

        UASSERT_OBJ(scopedDriverNump, assignps[0].first,
                    "Scoped packed driver materialization needs a name counter");
        FileLine* const flp = assignps[0].first->fileline();
        AstNodeExpr* const valueTargetBasep = valueBaseRefp->cloneTree(false);
        AstNodeExpr* const xzTargetBasep = xzBaseRefp->cloneTree(false);
        const uint32_t baseWidth = static_cast<uint32_t>(valueBaseRefp->width());
        AstNode* insertAfterp = assignps[0].second;
        for (PackedDriver& driver : drivers) {
            AstScope* driverScopep = nullptr;
            for (AstNode* parentp = driver.valuep; parentp; parentp = parentp->aboveLoopp()) {
                if ((driverScopep = VN_CAST(parentp, Scope))) break;
            }
            UASSERT_OBJ(driverScopep, driver.valuep,
                        "Scoped packed four-state driver has no enclosing scope");
            const string baseName
                = "__VfourstateScopedDriver" + cvtToStr((*scopedDriverNump)++);
            driver.valueDriverp
                = driverScopep->createTemp(baseName + "__Vvalue", driver.valuep->lhsp()->dtypep());
            driver.xzDriverp
                = driverScopep->createTemp(baseName + "__Vxz", driver.xzp->lhsp()->dtypep());

            driver.valuep->lhsp()->unlinkFrBack()->deleteTree();
            driver.xzp->lhsp()->unlinkFrBack()->deleteTree();
            driver.valuep->lhsp(new AstVarRef{flp, driver.valueDriverp, VAccess::WRITE});
            driver.xzp->lhsp(new AstVarRef{flp, driver.xzDriverp, VAccess::WRITE});
            driver.valuep->dtypeFrom(driver.valuep->lhsp());
            driver.xzp->dtypeFrom(driver.xzp->lhsp());
            driver.valuep->fourstateNetDriverId(0);
            driver.valuep->fourstateNetDriverPlane(0);
            driver.xzp->fourstateNetDriverId(0);
            driver.xzp->fourstateNetDriverPlane(0);
        }

        for (size_t i = 1; i < boundaries.size(); ++i) {
            const uint32_t begin = boundaries[i - 1];
            const uint32_t end = boundaries[i];
            const uint32_t width = end - begin;
            std::vector<FourstatePair> refs;
            std::vector<std::pair<VStrength, VStrength>> strengths;
            for (const PackedDriver& driver : drivers) {
                if (driver.lsb > begin || driver.lsb + driver.width < end) continue;
                AstNodeExpr* valuep
                    = new AstVarRef{flp, driver.valueDriverp, VAccess::READ};
                AstNodeExpr* xzp = new AstVarRef{flp, driver.xzDriverp, VAccess::READ};
                const uint32_t offset = begin - driver.lsb;
                if (offset || width != driver.width) {
                    valuep = new AstSel{flp, valuep, static_cast<int>(offset),
                                        static_cast<int>(width)};
                    xzp = new AstSel{flp, xzp, static_cast<int>(offset),
                                     static_cast<int>(width)};
                }
                refs.push_back({valuep, xzp});
                strengths.emplace_back(driver.valuep->fourstateStrength0(),
                                       driver.valuep->fourstateStrength1());
            }
            if (refs.empty()) continue;  // LCOV_EXCL_LINE

            FourstatePair result = refs[0];
            if (refs.size() > 1) {
                bool equalStrengths = strengths[0].first == strengths[0].second;
                for (size_t j = 1; j < strengths.size() && equalStrengths; ++j) {
                    equalStrengths = strengths[j].first == strengths[j].second
                                     && strengths[j].first == strengths[0].first;
                }
                result = strengthAware && !equalStrengths
                             ? resolveStrengthDrivers(std::move(refs), strengths)
                             : buildTree(std::move(refs), reducer);
            }

            AstNodeExpr* valueTargetp = valueTargetBasep->cloneTree(false);
            AstNodeExpr* xzTargetp = xzTargetBasep->cloneTree(false);
            if (begin || width != baseWidth) {
                valueTargetp = new AstSel{flp, valueTargetp, static_cast<int>(begin),
                                          static_cast<int>(width)};
                xzTargetp = new AstSel{flp, xzTargetp, static_cast<int>(begin),
                                       static_cast<int>(width)};
            }
            AstAssignW* const valueResolverp
                = new AstAssignW{flp, valueTargetp, result.valuep};
            AstAssignW* const xzResolverp = new AstAssignW{flp, xzTargetp, result.xzp};
            valueResolverp->addNextHere(xzResolverp);
            insertAfterp->addNextHere(valueResolverp);
            insertAfterp = xzResolverp;
            FourstateLogicTypePropagator{valueResolverp};
            FourstateLogicTypePropagator{xzResolverp};
        }
        VL_DO_DANGLING(valueTargetBasep->deleteTree(), valueTargetBasep);
        VL_DO_DANGLING(xzTargetBasep->deleteTree(), xzTargetBasep);
        return true;
    }

    static void addOrTerm(AstNodeExpr*& accump, AstNodeExpr* const termp) {
        if (!accump) {
            accump = termp;
        } else {
            accump = new AstOr{termp->fileline(), accump, termp};
        }
    }

    static FourstatePair
    resolveStrengthDrivers(std::vector<FourstatePair> drivers,
                           const std::vector<std::pair<VStrength, VStrength>>& strengths) {
        UASSERT(!drivers.empty(), "Cannot resolve an empty four-state strength driver set");
        UASSERT(drivers.size() == strengths.size(),
                "Four-state strength driver metadata size mismatch");
        static constexpr size_t NUM_STRENGTHS = VStrength::SUPPLY + 1;
        std::array<AstNodeExpr*, NUM_STRENGTHS> knownZeroAtStrength{};
        std::array<AstNodeExpr*, NUM_STRENGTHS> knownOneAtStrength{};
        std::array<AstNodeExpr*, NUM_STRENGTHS> possibleZeroAtStrength{};
        std::array<AstNodeExpr*, NUM_STRENGTHS> possibleOneAtStrength{};
        AstNodeExpr* const shapeRefp = drivers[0].valuep->cloneTree(false);

        for (size_t i = 0; i < drivers.size(); ++i) {
            FourstatePair& driver = drivers[i];
            FileLine* const flp = driver.valuep->fileline();
            const VStrength strength0 = strengths[i].first;
            const VStrength strength1 = strengths[i].second;
            AstNodeExpr* const knownZerop
                = new AstAnd{flp, new AstNot{flp, driver.valuep->cloneTree(false)},
                             new AstNot{flp, driver.xzp->cloneTree(false)}};
            AstNodeExpr* const knownOnep
                = new AstAnd{flp, driver.valuep->cloneTree(false),
                             new AstNot{flp, driver.xzp->cloneTree(false)}};
            AstNodeExpr* const unknownp
                = new AstAnd{flp, driver.valuep->cloneTree(false), driver.xzp->cloneTree(false)};

            if (strength0 != VStrength::HIGHZ) {
                addOrTerm(knownZeroAtStrength[strength0.m_e], knownZerop);
                addOrTerm(
                    possibleZeroAtStrength[strength0.m_e],
                    new AstOr{flp, knownZerop->cloneTree(false), unknownp->cloneTree(false)});
            } else {
                VL_DO_DANGLING(knownZerop->deleteTree(), knownZerop);
            }
            if (strength1 != VStrength::HIGHZ) {
                addOrTerm(knownOneAtStrength[strength1.m_e], knownOnep);
                addOrTerm(possibleOneAtStrength[strength1.m_e],
                          new AstOr{flp, knownOnep->cloneTree(false), unknownp->cloneTree(false)});
            } else {
                VL_DO_DANGLING(knownOnep->deleteTree(), knownOnep);
            }
            VL_DO_DANGLING(unknownp->deleteTree(), unknownp);
            VL_DO_DANGLING(driver.valuep->deleteTree(), driver.valuep);
            VL_DO_DANGLING(driver.xzp->deleteTree(), driver.xzp);
        }

        AstNodeExpr* possibleZeroAtOrAbovep = nullptr;
        AstNodeExpr* possibleOneAtOrAbovep = nullptr;
        AstNodeExpr* knownResolvedZerop = nullptr;
        AstNodeExpr* knownResolvedOnep = nullptr;
        for (int level = VStrength::SUPPLY; level > VStrength::HIGHZ; --level) {
            AstNodeExpr* const possibleZerop = possibleZeroAtStrength[level];
            AstNodeExpr* const possibleOnep = possibleOneAtStrength[level];
            if (possibleZerop) addOrTerm(possibleZeroAtOrAbovep, possibleZerop);
            if (possibleOnep) addOrTerm(possibleOneAtOrAbovep, possibleOnep);

            if (AstNodeExpr* const knownZerop = knownZeroAtStrength[level]) {
                AstNodeExpr* const noOpposingOnep
                    = possibleOneAtOrAbovep
                          ? static_cast<AstNodeExpr*>(new AstNot{
                                knownZerop->fileline(), possibleOneAtOrAbovep->cloneTree(false)})
                          : static_cast<AstNodeExpr*>(createZeroOrOnesp(knownZerop, true));
                addOrTerm(knownResolvedZerop,
                          new AstAnd{knownZerop->fileline(), knownZerop, noOpposingOnep});
            }
            if (AstNodeExpr* const knownOnep = knownOneAtStrength[level]) {
                AstNodeExpr* const noOpposingZerop
                    = possibleZeroAtOrAbovep
                          ? static_cast<AstNodeExpr*>(new AstNot{
                                knownOnep->fileline(), possibleZeroAtOrAbovep->cloneTree(false)})
                          : static_cast<AstNodeExpr*>(createZeroOrOnesp(knownOnep, true));
                addOrTerm(knownResolvedOnep,
                          new AstAnd{knownOnep->fileline(), knownOnep, noOpposingZerop});
            }
        }

        AstNodeExpr* activep = nullptr;
        if (possibleZeroAtOrAbovep) addOrTerm(activep, possibleZeroAtOrAbovep);
        if (possibleOneAtOrAbovep) addOrTerm(activep, possibleOneAtOrAbovep);
        if (!activep) {
            AstNodeExpr* const valuep = createZeroOrOnesp(shapeRefp);
            AstNodeExpr* const xzp = createZeroOrOnesp(shapeRefp, true);
            VL_DO_DANGLING(shapeRefp->deleteTree(), shapeRefp);
            return {valuep, xzp};
        }
        if (!knownResolvedZerop) knownResolvedZerop = createZeroOrOnesp(activep);
        if (!knownResolvedOnep) knownResolvedOnep = createZeroOrOnesp(activep);
        AstNodeExpr* const valuep
            = new AstAnd{activep->fileline(), activep,
                         new AstNot{activep->fileline(), knownResolvedZerop->cloneTree(false)}};
        AstNodeExpr* const xzp
            = new AstNot{activep->fileline(),
                         new AstOr{activep->fileline(), knownResolvedZerop, knownResolvedOnep}};
        VL_DO_DANGLING(shapeRefp->deleteTree(), shapeRefp);
        return {valuep, xzp};
    }

    template <typename Reducer_T>
    static FourstatePair buildTree(std::vector<FourstatePair> exprps, Reducer_T&& reducer) {
        static_assert(ReducerTrait<Reducer_T>::value, "Reducer_T shall fullfill reducer trait");
        while (exprps.size() > 1) {
            const size_t halfSize = exprps.size() / 2;
            for (size_t i = 0; i < halfSize; ++i) {
                exprps[i] = reducer(exprps[i], exprps.back());
                exprps.pop_back();
            }
        }
        return exprps[0];
    }
    template <typename Reducer_T>
    static void reduceAssignWs(const std::vector<std::pair<AstAssignW*, AstAssignW*>>& assignps,
                               Reducer_T&& reducer, const bool strengthAware, const bool scoped,
                               uint32_t* const scopedDriverNump = nullptr,
                               ScopedDriverStats* const scopedStatsp = nullptr) {
        if (assignps.size() < 2) return;
        if (scoped
            && reduceScopedPackedAssignWs(assignps, reducer, strengthAware,
                                           scopedDriverNump)) {
            return;
        }
        const bool disjointPackedDrivers = packedDriverRangesDisjoint(assignps);
        // Ordinary nets must retain their original drivers until hierarchy aliases have
        // resolved. A module-local A/B result cannot summarize a mixed-strength subnet:
        // its effective strength can change when any original driver becomes Z.
        if (strengthAware && !scoped && VN_IS(assignps[0].first->lhsp(), NodeVarRef)) return;
        const VStrength firstStrength = assignps[0].first->fourstateStrength0();
        bool equalStrengths = firstStrength == assignps[0].first->fourstateStrength1();
        for (size_t i = 1; i < assignps.size() && equalStrengths; ++i) {
            const VStrength strength = assignps[i].first->fourstateStrength0();
            equalStrengths = strength == assignps[i].first->fourstateStrength1();
            equalStrengths = equalStrengths && strength == firstStrength;
        }
        if (scopedStatsp) {
            if (disjointPackedDrivers) {
                scopedStatsp->disjointDrivers += assignps.size();
                ++scopedStatsp->disjointTargets;
            } else {
                scopedStatsp->fallbackDrivers += assignps.size();
                ++scopedStatsp->fallbackTargets;
                scopedStatsp->maxFallbackDrivers
                    = std::max(scopedStatsp->maxFallbackDrivers, assignps.size());
            }
        }
        if (!disjointPackedDrivers && !equalStrengths && !strengthAware) {
            assignps[0].first->v3warn(
                E_UNSUPPORTED, "Unsupported: Four-state multi-driver nets with unequal strengths");
            return;
        }

        if (!scoped) {
            // Preserve every original continuous driver as an independently scheduled
            // calculation.  Folding their RHS expressions directly into the first AssignW and
            // deleting the other AssignWs breaks the lifetime of four-state precalculation
            // temporaries: later optimization can remove the producers while the folded resolver
            // still reads them.  It also clones large RHS trees into the resolution formula.
            //
            // Materialize each A/B driver into private two-state wires instead.  The resolver
            // reads only those wires, so normal scheduling keeps each producer alive and the
            // reduction tree stays compact.
            AstNodeModule* modp = nullptr;
            for (AstNode* parentp = assignps[0].first; parentp; parentp = parentp->aboveLoopp()) {
                if ((modp = VN_CAST(parentp, NodeModule))) break;
            }
            UASSERT_OBJ(modp, assignps[0].first,
                        "Four-state continuous driver has no enclosing module");

            FileLine* const flp = assignps[0].first->fileline();
            AstNodeExpr* const valueTargetp = assignps[0].first->lhsp()->cloneTree(false);
            AstNodeExpr* const xzTargetp = assignps[0].second->lhsp()->cloneTree(false);
            const uint32_t resolverId = assignps[0].first->fourstateNetDriverId();
            std::vector<FourstatePair> driverRefs;
            std::vector<std::pair<VStrength, VStrength>> driverStrengths;
            driverRefs.reserve(assignps.size());
            driverStrengths.reserve(assignps.size());
            for (const auto& assignp : assignps) {
                driverStrengths.emplace_back(assignp.first->fourstateStrength0(),
                                             assignp.first->fourstateStrength1());
                const uint32_t driverId = assignp.first->fourstateNetDriverId();
                AstVar* const valueDriverp = new AstVar{
                    flp, VVarType::WIRE, "__VfourstateDriver" + cvtToStr(driverId) + "__Vvalue",
                    assignp.first->lhsp()->dtypep()};
                AstVar* const xzDriverp = new AstVar{
                    flp, VVarType::WIRE, "__VfourstateDriver" + cvtToStr(driverId) + "__Vxz",
                    assignp.second->lhsp()->dtypep()};
                valueDriverp->noSubst(true);
                xzDriverp->noSubst(true);
                modp->addStmtsp(valueDriverp);
                modp->addStmtsp(xzDriverp);

                assignp.first->lhsp()->unlinkFrBack()->deleteTree();
                assignp.second->lhsp()->unlinkFrBack()->deleteTree();
                assignp.first->lhsp(new AstVarRef{flp, valueDriverp, VAccess::WRITE});
                assignp.second->lhsp(new AstVarRef{flp, xzDriverp, VAccess::WRITE});
                assignp.first->dtypeFrom(assignp.first->lhsp());
                assignp.second->dtypeFrom(assignp.second->lhsp());
                assignp.first->fourstateNetDriverId(0);
                assignp.first->fourstateNetDriverPlane(0);
                assignp.second->fourstateNetDriverId(0);
                assignp.second->fourstateNetDriverPlane(0);
                driverRefs.push_back({new AstVarRef{flp, valueDriverp, VAccess::READ},
                                      new AstVarRef{flp, xzDriverp, VAccess::READ}});
            }

            FourstatePair result{nullptr, nullptr};
            if (disjointPackedDrivers) {
                result = buildTree(std::move(driverRefs), disjointPackedReducer);
            } else if (equalStrengths) {
                result = buildTree(std::move(driverRefs), reducer);
            } else {
                result = resolveStrengthDrivers(std::move(driverRefs), driverStrengths);
            }
            AstAssignW* const valueResolverp = new AstAssignW{flp, valueTargetp, result.valuep};
            AstAssignW* const xzResolverp = new AstAssignW{flp, xzTargetp, result.xzp};
            valueResolverp->fourstateNetDriverId(resolverId);
            valueResolverp->fourstateNetDriverPlane(1);
            xzResolverp->fourstateNetDriverId(resolverId);
            xzResolverp->fourstateNetDriverPlane(2);
            valueResolverp->addNextHere(xzResolverp);
            modp->addStmtsp(new AstAlways{valueResolverp});
            FourstateLogicTypePropagator{valueResolverp};
            FourstateLogicTypePropagator{xzResolverp};
            return;
        }

        if (scoped) {
            UASSERT_OBJ(scopedDriverNump, assignps[0].first,
                        "Scoped four-state driver materialization needs a name counter");
            FileLine* const flp = assignps[0].first->fileline();
            AstNodeExpr* const valueTargetp = assignps[0].first->lhsp()->cloneTree(false);
            AstNodeExpr* const xzTargetp = assignps[0].second->lhsp()->cloneTree(false);
            std::vector<FourstatePair> driverRefs;
            std::vector<std::pair<VStrength, VStrength>> driverStrengths;
            driverRefs.reserve(assignps.size());
            driverStrengths.reserve(assignps.size());
            for (const auto& assignp : assignps) {
                driverStrengths.emplace_back(assignp.first->fourstateStrength0(),
                                             assignp.first->fourstateStrength1());
                AstScope* driverScopep = nullptr;
                for (AstNode* parentp = assignp.first; parentp; parentp = parentp->aboveLoopp()) {
                    if ((driverScopep = VN_CAST(parentp, Scope))) break;
                }
                UASSERT_OBJ(driverScopep, assignp.first,
                            "Four-state continuous driver has no enclosing scope");
                const std::string baseName
                    = "__VfourstateScopedDriver" + cvtToStr((*scopedDriverNump)++);
                AstVarScope* const valueDriverp = driverScopep->createTemp(
                    baseName + "__Vvalue", assignp.first->lhsp()->dtypep());
                AstVarScope* const xzDriverp = driverScopep->createTemp(
                    baseName + "__Vxz", assignp.second->lhsp()->dtypep());

                assignp.first->lhsp()->unlinkFrBack()->deleteTree();
                assignp.second->lhsp()->unlinkFrBack()->deleteTree();
                assignp.first->lhsp(new AstVarRef{flp, valueDriverp, VAccess::WRITE});
                assignp.second->lhsp(new AstVarRef{flp, xzDriverp, VAccess::WRITE});
                assignp.first->dtypeFrom(assignp.first->lhsp());
                assignp.second->dtypeFrom(assignp.second->lhsp());
                assignp.first->fourstateNetDriverId(0);
                assignp.first->fourstateNetDriverPlane(0);
                assignp.second->fourstateNetDriverId(0);
                assignp.second->fourstateNetDriverPlane(0);
                driverRefs.push_back({new AstVarRef{flp, valueDriverp, VAccess::READ},
                                      new AstVarRef{flp, xzDriverp, VAccess::READ}});
            }

            FourstatePair result{nullptr, nullptr};
            if (disjointPackedDrivers) {
                result = buildTree(std::move(driverRefs), disjointPackedReducer);
            } else if (equalStrengths) {
                result = buildTree(std::move(driverRefs), reducer);
            } else {
                result = resolveStrengthDrivers(std::move(driverRefs), driverStrengths);
            }
            AstAssignW* const valueResolverp = new AstAssignW{flp, valueTargetp, result.valuep};
            AstAssignW* const xzResolverp = new AstAssignW{flp, xzTargetp, result.xzp};
            valueResolverp->addNextHere(xzResolverp);
            assignps[0].second->addNextHere(valueResolverp);
            FourstateLogicTypePropagator{valueResolverp};
            FourstateLogicTypePropagator{xzResolverp};
            return;
        }
    }

    template <typename Reducer_T>
    static void triorTriandReduce(const NetToAssignWps& assignWs, Reducer_T&& reducer,
                                  const bool strengthAware) {
        for (const auto& pair : assignWs) {
            reduceAssignWs(pair.second, reducer, strengthAware, false);
        }
    }

    static AstConst* createZeroOrOnesp(const AstNodeExpr* const exprp, const bool ones = false) {
        if (exprp->dtypep()->skipRefp()->isString()) {
            UASSERT_OBJ(!ones, exprp, "String expression cannot have an all-ones default");
            AstConst* const resultp = new AstConst{exprp->fileline(), AstConst::String{}, ""};
            setFourstate(resultp, false);
            return resultp;
        }
        AstConst* const resultp
            = new AstConst{exprp->fileline(), AstConst::WidthedValue{}, exprp->width(), 0};
        resultp->dtypeSetBitUnsized(exprp->width(), exprp->widthMin(), exprp->dtypep()->numeric());
        if (ones) resultp->num().setAllBits1();
        setFourstate(resultp, false);
        return resultp;
    }

    // {whether supported, whether four state} - second is needed for the recursion
    static std::pair<bool, bool> isDTypepSupported(const AstNodeDType* const dtypep) {
        if (const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType)) {
            return {true, basicp->isFourstate()};
        }
        if (const AstNodeUOrStructDType* const containerDTypep
            = VN_CAST(dtypep, NodeUOrStructDType)) {
            return {containerDTypep->packed() || !containerDTypep->isFourstate(),
                    containerDTypep->isFourstate()};
        }
        if (const AstSampleQueueDType* const containerDTypep = VN_CAST(dtypep, SampleQueueDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return subDtype;
        }
        if (const AstQueueDType* const containerDTypep = VN_CAST(dtypep, QueueDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return {subDtype.first, subDtype.second};
        }
        if (const AstAssocArrayDType* const containerDTypep = VN_CAST(dtypep, AssocArrayDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return {subDtype.first, subDtype.second};
        }
        if (const AstDynArrayDType* const containerDTypep = VN_CAST(dtypep, DynArrayDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return {subDtype.first, subDtype.second};
        }
        if (const AstUnpackArrayDType* const containerDTypep = VN_CAST(dtypep, UnpackArrayDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return subDtype;
        }
        if (const AstPackArrayDType* const containerDTypep = VN_CAST(dtypep, PackArrayDType)) {
            std::pair<bool, bool> subDtype
                = isDTypepSupported(containerDTypep->subDTypep()->skipRefp());
            return subDtype;
        }
        return {true, false};
    }

    void assignWConflictResolution(const AssignWTarget& target, AstAssignW* const assignwValuep,
                                   AstAssignW* const assignwXzp) {
        AstVar* const varp = const_cast<AstVar*>(target.varp);
        // Assignments to different things are unsupported
        switch (varp->varType()) {
        case VVarType::TRIOR:
            m_assignWToTrior[target].emplace_back(assignwValuep, assignwXzp);
            break;
        case VVarType::TRIAND:
            m_assignWToTriand[target].emplace_back(assignwValuep, assignwXzp);
            break;
        case VVarType::BLOCKTEMP:
            // V3Const evaluates an impure RHS of a concatenated continuous assignment once
            // into a module-level block temporary, then continuously drives each original net
            // from slices of that temporary. It is therefore a generated net driver here, not
            // procedural storage.
            m_assignWToWire[target].emplace_back(assignwValuep, assignwXzp);
            break;
        case VVarType::VAR:
        case VVarType::TRIWIRE:
        case VVarType::PORT:  // The issue with ports is that we lose information about the wire
                              // type (tri/triand/trior)
        case VVarType::WIRE:
            m_assignWToWire[target].emplace_back(assignwValuep, assignwXzp);
            break;
        case VVarType::SUPPLY0:
        case VVarType::SUPPLY1:
        case VVarType::TRI0:
        case VVarType::TRI1:
            m_assignWToWire[target].emplace_back(assignwValuep, assignwXzp);
            break;
        default:  // LCOV_EXCL_LINE
            assignwValuep->v3fatalSrc(
                "Unexpected variable type on lhs of assign: " << varp->varType().ascii());
            break;
        }
    }

    class StatementPlaceHolder final {
        FourstateVisitor& m_visitor;
        AstNodeStmt* const m_prevStmtp;
        AstNode** const m_prevExpressionPrecalculationpp;
        AstNodeStmt* const m_stmtp;

    public:
        explicit StatementPlaceHolder(FourstateVisitor& visitor, FileLine* const flp)
            : m_visitor{visitor}
            , m_prevStmtp{m_visitor.m_currentStmtp}
            , m_prevExpressionPrecalculationpp{m_visitor.m_expressionPrecalculationpp}
            , m_stmtp{new AstBegin{flp, "", nullptr, true}} {
            m_visitor.m_currentStmtp = m_stmtp;
            // A repeatedly evaluated expression captures its helper statements in an
            // AstExprStmt.  Nested short-circuit branches must still insert their helpers into
            // this placeholder, not flatten them into the outer capture list, or `a && b` will
            // evaluate and overwrite the result with `b` even when `a` is false.
            m_visitor.m_expressionPrecalculationpp = nullptr;
        }
        ~StatementPlaceHolder() {
            UASSERT_OBJ(m_stmtp->backp(), m_stmtp,
                        "Placeholder statement never used - maybe it is unnecessary?");
            m_stmtp->unlinkFrBack()->deleteTree();
            m_visitor.m_currentStmtp = m_prevStmtp;
            m_visitor.m_expressionPrecalculationpp = m_prevExpressionPrecalculationpp;
        }
        AstNodeStmt* stmtp() const { return m_stmtp; }
    };

    struct TmpVarsReleaser final {
        FourstateVisitor& m_visitor;
        const size_t m_tmpVarpsInUseLen;
        const bool m_reuse;
        explicit TmpVarsReleaser(FourstateVisitor& visitor, const bool reuse = true)
            : m_visitor{visitor}
            , m_tmpVarpsInUseLen{m_visitor.m_tmpVarpsInUse.size()}
            , m_reuse{reuse} {}
        ~TmpVarsReleaser() {
            UASSERT(m_tmpVarpsInUseLen <= m_visitor.m_tmpVarpsInUse.size(),
                    "There is less used tmp variables than before");
            if (m_reuse) {
                for (size_t i = m_tmpVarpsInUseLen; i < m_visitor.m_tmpVarpsInUse.size(); ++i) {
                    AstVar* const varp = m_visitor.m_tmpVarpsInUse[i];
                    m_visitor
                        .m_tmpUnusedVarps[varp->dtypep()->numeric().isSigned() ? 1 : 0]
                                         [varp->width()]
                        .push_back(varp);
                }
            }
            m_visitor.m_tmpVarpsInUse.resize(m_tmpVarpsInUseLen);
        }
    };

    // Takes expression or AstVar and creates a new temporary variable
    AstVar* createTmp(AstNode* const nodep) {
        UASSERT_OBJ(
            VN_IS(nodep, NodeExpr) || VN_IS(nodep, Var), nodep,
            "This function shall only be called on expressions or variables, but was called on: "
                << nodep);
        UASSERT_OBJ(m_currentTmpSpotp, nodep, "No where to place tmp variable");
        AstNodeDType* const dtypep = nodep->dtypep();
        auto& pool = m_tmpUnusedVarps[dtypep->numeric().isSigned() ? 1 : 0];
        if (!pool[dtypep->width()].empty()) {
            AstVar* varp = pool[dtypep->width()].back();
            pool[dtypep->width()].pop_back();
            return varp;
        }
        AstVar* const varp = new AstVar{nodep->fileline(), VVarType::STMTTEMP, tmpName(nodep),
                                        VFlagBitPacked{}, nodep->width()};
        m_currentTmpSpotp->addHereThisAsNext(varp);
        varp->funcLocal(m_tmpFuncLocal);
        varp->noSubst(true);
        m_tmpVarpsInUse.push_back(varp);
        return varp;
    }
    AstVar* createTypedTmp(AstNodeExpr* const exprp) {
        UASSERT_OBJ(m_currentTmpSpotp, exprp, "No where to place tmp variable");
        AstVar* const varp
            = new AstVar{exprp->fileline(), VVarType::STMTTEMP, tmpName(exprp), exprp->dtypep()};
        m_currentTmpSpotp->addHereThisAsNext(varp);
        varp->funcLocal(m_tmpFuncLocal);
        varp->noSubst(true);
        return varp;
    }
    void splitVar(AstVar* const varp) {
        UASSERT_OBJ(needsSplitting(varp->dtypep()), varp,
                    "Split shall be called only on four-state variables");
        if (getValuePartVarp(varp)) return;
        const VVarType originalVarType = varp->varType();
        const bool implicitPull
            = originalVarType == VVarType::TRI0 || originalVarType == VVarType::TRI1;
        const bool implicitSupply
            = originalVarType == VVarType::SUPPLY0 || originalVarType == VVarType::SUPPLY1;
        m_varpsToRemove.push_back(varp);
        if (AstNodeFTask* const ftaskp = m_currentFTaskp) {
            if (ftaskp->fvarp() == varp) {
                AstVar* const portEndp = getFTaskPortHelper(ftaskp).lastp();
                AstVar* const returnValuep = new AstVar{varp->fileline(), VVarType::PORT,
                                                        varp->name() + FOURSTATE_VALUE_SUFFIX,
                                                        VFlagBitPacked{}, varp->width()};
                AstVar* const returnXzp = new AstVar{varp->fileline(), VVarType::PORT,
                                                     varp->name() + FOURSTATE_XZ_SUFFIX,
                                                     VFlagBitPacked{}, varp->width()};
                returnValuep->direction(VDirection::OUTPUT);
                returnXzp->direction(VDirection::OUTPUT);
                // Preserve that the A plane carries the source function return across a DPI
                // boundary. Ordinary functions have already been converted to void helpers with
                // A and B output arguments; marking A as a C return there makes V3EmitC omit it
                // from the helper signature while call sites still pass both outputs.
                if (ftaskp->dpiImport() || ftaskp->dpiExport()) returnValuep->funcReturn(true);
                returnValuep->funcLocal(true);
                returnXzp->funcLocal(true);
                returnValuep->lifetime(VLifetime::AUTOMATIC_IMPLICIT);
                returnXzp->lifetime(VLifetime::AUTOMATIC_IMPLICIT);
                returnValuep->trace(varp->isTrace());
                returnValuep->fourstateOriginalDTypeKwd(fourstateLeafKeyword(varp->dtypep()));
                returnXzp->fourstateOriginalDTypeKwd(fourstateLeafKeyword(varp->dtypep()));
                if (ftaskp->dpiImport() || ftaskp->dpiExport()) returnXzp->isInternal(true);
                FileLine* const flp = varp->fileline();
                // CReset is not used because V3Task may inline function call and then CReset will
                // be assigned to tmp variable - which does not contain information whether it is
                // used as an complement or what
                AstConst* const constp
                    = new AstConst{flp, AstConst::DTyped{}, returnXzp->dtypep()};
                constp->num().setAllBits1();
                AstAssign* const valueResetp
                    = new AstAssign{flp, new AstVarRef{flp, returnValuep, VAccess::WRITE},
                                    constp->cloneTree(false)};
                AstAssign* const xzResetp
                    = new AstAssign{flp, new AstVarRef{flp, returnXzp, VAccess::WRITE}, constp};
                if (portEndp) {
                    portEndp->addNextHere(xzResetp);
                    portEndp->addNextHere(valueResetp);
                    portEndp->addNextHere(returnXzp);
                    portEndp->addNextHere(returnValuep);
                } else if (AstNode* const stmtp = ftaskp->stmtsp()) {
                    stmtp->addHereThisAsNext(returnValuep);
                    stmtp->addHereThisAsNext(returnXzp);
                    stmtp->addHereThisAsNext(valueResetp);
                    stmtp->addHereThisAsNext(xzResetp);
                } else {
                    ftaskp->addStmtsp(returnValuep);
                    ftaskp->addStmtsp(returnXzp);
                    ftaskp->addStmtsp(valueResetp);
                    ftaskp->addStmtsp(xzResetp);
                }
                FourstateLogicTypePropagator{ftaskp};
                setValuePartVarp(varp, returnValuep);
                returnValuep->fourstateComplementp(returnXzp);
                ftaskp->dtypeSetVoid();
                return;
            }
        }
        AstVar* const newXzp = varp->cloneTree(false);
        newXzp->name(newXzp->name() + FOURSTATE_XZ_SUFFIX);
        if (implicitPull || implicitSupply) newXzp->varType(VVarType::WIRE);
        newXzp->fourstateOriginalDTypeKwd(fourstateLeafKeyword(varp->dtypep()));
        if (m_currentFTaskp && (m_currentFTaskp->dpiImport() || m_currentFTaskp->dpiExport())) {
            newXzp->isInternal(true);
        }
        newXzp->dtypep(twoStatePlaneDType(varp->dtypep()));
        if (AstNodeExpr* const valuep = VN_CAST(newXzp->valuep(), NodeExpr)) {
            pushDeletep(valuep->unlinkFrBack());
            newXzp->valuep(getFourstateExpressionXZ(valuep));
        }
        varp->addNextHere(newXzp);
        AstVar* const newValuep = varp->cloneTree(false);
        newValuep->name(newValuep->name() + FOURSTATE_VALUE_SUFFIX);
        if (implicitPull || implicitSupply) newValuep->varType(VVarType::WIRE);
        newValuep->trace(varp->isTrace());
        newValuep->fourstateOriginalDTypeKwd(fourstateLeafKeyword(varp->dtypep()));
        newValuep->dtypep(twoStatePlaneDType(varp->dtypep()));
        if (AstNodeExpr* const valuep = VN_CAST(newValuep->valuep(), NodeExpr)) {
            pushDeletep(valuep->unlinkFrBack());
            newValuep->valuep(getFourstateExpressionValue(valuep));
        }
        newValuep->fourstateComplementp(newXzp);
        varp->addNextHere(newValuep);
        setValuePartVarp(varp, newValuep);
        // Both A/B declarations now own transformed clones of the initializer.  The original
        // declaration is retained temporarily so remaining references can be redirected, but it
        // is deleted at the end of this pass.  Drop its obsolete initializer now so the final
        // four-state completeness check does not inspect an intentionally unlowered expression.
        if (AstNode* const valuep = varp->valuep()) pushDeletep(valuep->unlinkFrBack());
        if (implicitPull || implicitSupply) {
            UASSERT_OBJ(m_modp, varp, "Implicit net driver has no enclosing module");
            const bool driveOne
                = originalVarType == VVarType::TRI1 || originalVarType == VVarType::SUPPLY1;
            AstVarRef* const targetp = new AstVarRef{varp->fileline(), varp, VAccess::WRITE};
            // Width processing is complete. An implicit pull/supply drives every bit,
            // not a one-bit constant zero-extended to the net's width.
            AstAssignW* const assignp
                = new AstAssignW{varp->fileline(), targetp, createZeroOrOnesp(targetp, driveOne)};
            const VStrength strength
                = implicitSupply ? VStrength{VStrength::SUPPLY} : VStrength{VStrength::PULL};
            assignp->strengthSpecp(new AstStrengthSpec{varp->fileline(), strength, strength});
            AstAlways* const alwaysp = new AstAlways{assignp};
            m_modp->addStmtsp(alwaysp);
            FourstateLogicTypePropagator{alwaysp};
            iterate(alwaysp);
        }
    }
    static AstVar* getSplittedValue(AstVar* const varp) {
        UASSERT_OBJ(needsSplitting(varp->dtypep()), varp,
                    "Split shall be called only on four-state variables");
        AstVar* const result = getValuePartVarp(varp);
        UASSERT_OBJ(result, varp, "Variable shall be split first");
        return result;
    }
    static AstVar* getSplittedXZ(AstVar* const varp) {
        return getSplittedValue(varp)->fourstateComplementp();
    }
    const FTaskPortsHelper& getFTaskPortHelper(AstNodeFTask* const ftaskp) {
        if (ftaskp->user1()) return m_ftaskPortHelpers[ftaskp->user1() - 1];
        ftaskp->user1(m_ftaskPortHelpers.size() + 1);
        m_ftaskPortHelpers.emplace_back(static_cast<const AstNodeFTask*>(ftaskp));
        return m_ftaskPortHelpers.back();
    }
    void addPrecalculation(AstNode* const nodep) {
        FourstateLogicTypePropagator{nodep};
        if (m_expressionPrecalculationpp) {
            // Captured statements are not revisited by the containing statement iterator.
            // Lower them in a local list so nested helpers stay inside the repeated or lazy
            // expression instead of escaping to its containing wait, sensitivity, or filter.
            AstBegin* const beginp = new AstBegin{nodep->fileline(), "", nodep, true};
            {
                VL_RESTORER(m_expressionPrecalculationpp);
                m_expressionPrecalculationpp = nullptr;
                iterate(beginp);
            }
            *m_expressionPrecalculationpp = AstNode::addNextNull(
                *m_expressionPrecalculationpp, beginp->stmtsp()->unlinkFrBackWithNext());
            VL_DO_DANGLING(pushDeletep(beginp), beginp);
        } else {
            UASSERT_OBJ(m_currentStmtp, nodep,
                        "No statement to receive four-state precalculation");
            // Function-local temporaries are inserted immediately before m_currentTmpSpotp.
            // When the first source statement itself needs a precalculation, that calculation
            // is also inserted before the source statement.  Keep the temporary insertion spot
            // at the start of the calculation list so temporaries discovered while lowering a
            // nested short-circuit operand are declared before their first use.
            if (m_currentTmpSpotp == m_currentStmtp) m_currentTmpSpotp = nodep;
            m_currentStmtp->addHereThisAsNext(nodep);
        }
    }

    static bool isCoverageOnlyExprStmt(const AstExprStmt* const nodep) {
        bool found = false;
        for (const AstNode* stmtp = nodep->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (VN_IS(stmtp, Comment)) continue;
            if (!VN_IS(stmtp, CoverInc)) return false;
            found = true;
        }
        return found;
    }

    struct ConditionalCoverageInfo final {
        bool foundCoverage = false;
        bool pure = true;
        size_t maxDepth = 0;
    };

    static void analyzeConditionalCoverage(AstNodeExpr* const exprp, const size_t depth,
                                           ConditionalCoverageInfo& info) {
        if (AstExprStmt* const wrapperp = VN_CAST(exprp, ExprStmt)) {
            if (!isCoverageOnlyExprStmt(wrapperp)) {
                info.pure = false;
                return;
            }
            info.foundCoverage = true;
            analyzeConditionalCoverage(wrapperp->resultp(), depth, info);
            return;
        }
        if (AstCond* const condp = VN_CAST(exprp, Cond)) {
            const size_t nextDepth = depth + 1;
            info.maxDepth = std::max(info.maxDepth, nextDepth);
            if (!condp->condp()->isPure()) info.pure = false;
            analyzeConditionalCoverage(condp->thenp(), nextDepth, info);
            analyzeConditionalCoverage(condp->elsep(), nextDepth, info);
            return;
        }
        if (!exprp->isPure()) info.pure = false;
    }

    static bool isPureConditionalCoverage(AstNodeExpr* const exprp) {
        // Restrict this transformation to a conditional at the expression root. This is the
        // shape produced by branch coverage for nested ternaries and avoids inspecting ordinary
        // assignments in large designs.
        if (!VN_IS(exprp, Cond)) return false;
        ConditionalCoverageInfo info;
        analyzeConditionalCoverage(exprp, 0, info);
        // Shallow conditionals are cheaper as ordinary lazy lowering. Extracting their coverage
        // would add reachability temporaries throughout large designs for no compile-time gain.
        return info.pure && info.foundCoverage && info.maxDepth >= 8;
    }

    AstNode* unwrapConditionalCoverage(AstNodeExpr*& exprp) {
        AstExprStmt* const wrapperp = VN_CAST(exprp, ExprStmt);
        if (!wrapperp || !isCoverageOnlyExprStmt(wrapperp)) return nullptr;
        AstNode* const stmtsp = wrapperp->stmtsp()->unlinkFrBackWithNext();
        AstNodeExpr* const resultp = wrapperp->resultp()->unlinkFrBack();
        wrapperp->replaceWith(resultp);
        pushDeletep(wrapperp);
        exprp = resultp;
        return stmtsp;
    }

    void extractConditionalCoverage(AstNodeExpr* const exprp,
                                    AstVar* const parentReachVarp = nullptr) {
        AstCond* const condp = VN_CAST(exprp, Cond);
        if (!condp) return;
        FileLine* const flp = condp->fileline();
        for (const bool thenBranch : {true, false}) {
            AstNodeExpr* armp = thenBranch ? condp->thenp() : condp->elsep();
            AstNode* const coverp = unwrapConditionalCoverage(armp);

            AstVar* const reachVarp = createTmp(condp->condp());
            AstConst* const selectedValuep
                = thenBranch ? new AstConst{flp, AstConst::BitFalse{}}
                             : new AstConst{flp, AstConst::BitTrue{}};
            AstNodeExpr* reachablep = new AstNeqCase{
                flp, condp->condp()->cloneTree(false), selectedValuep};
            if (parentReachVarp) {
                reachablep = new AstLogAnd{
                    flp, new AstVarRef{flp, parentReachVarp, VAccess::READ}, reachablep};
            }
            addPrecalculation(
                new AstAssign{flp, new AstVarRef{flp, reachVarp, VAccess::WRITE}, reachablep});
            if (coverp) {
                addPrecalculation(new AstIf{
                    flp, new AstVarRef{flp, reachVarp, VAccess::READ}, coverp});
            }
            extractConditionalCoverage(armp, reachVarp);
        }
    }

    AstNodeExpr* getFourstateExpressionSelHandler(AstSel* const selp,
                                                  AstNodeExpr* const valueExprp,
                                                  const bool defaultsToZero) {
        // In two-state mode boundary checks are handled in V3Unknown
        FileLine* const flp = selp->fileline();
        AstNodeExpr* lsbp = selp->lsbp();
        V3Number maxmsb{flp, 32, static_cast<uint32_t>(selp->fromp()->dtypep()->width() - 1)};
        if (isStaticlyNGte(maxmsb, lsbp)) {
            if (!selp->fromp()->isPure()) {
                addPrecalculation(new AstStmtExpr{flp, valueExprp});
                // No precalculation of lsbp because right now:
                // isStaticlyNGte(lsbp) => VN_IS(lsbp, Const)
            } else {
                pushDeletep(valueExprp);
            }
            return createZeroOrOnesp(selp, !defaultsToZero);
        }
        AstSel* const newp = [selp] {
            AstNodeExpr* const fromp = selp->fromp()->unlinkFrBack();
            AstNodeExpr* const lsbp = selp->lsbp()->unlinkFrBack();
            AstSel* const newp = selp->cloneTree(false);
            selp->fromp(fromp);
            selp->lsbp(lsbp);
            return newp;
        }();
        setSelpHandled(newp);
        setTwostate(newp);
        newp->fromp(valueExprp);
        // The generated select reads one already-separated A/B plane.  Retaining the source
        // select's four-state dtype makes the debug propagation try to split it a second time,
        // which is visible when toggle coverage instruments a four-state packed struct member.
        // Mark it hard two-state instead of manufacturing a dtype for each selection; coverage
        // can create millions of these nodes in a large design.
        const bool isStaticlyInRange = V3Unknown::isStaticlyGte(maxmsb, lsbp);
        const bool isLsbpFourstate = isFourstate(lsbp);
        if (isStaticlyInRange && !isLsbpFourstate) {
            newp->lsbp(lsbp->cloneTree(false));
            return newp;
        }
        AstNodeExpr* conditionp;
        if (isLsbpFourstate) {
            // Any X/Z bit makes a dynamic packed selection invalid.  Reduce the mask to the
            // one-bit predicate expected by the bounds comparison below; using the vector mask
            // directly makes AstOr inherit the index width after the width pass has completed.
            conditionp = new AstRedOr{flp, getFourstateExpressionXZ(lsbp, isFourstate(selp))};
            if (!isStaticlyInRange) {
                conditionp
                    = new AstOr{flp, conditionp,
                                newIndexOutOfRange(flp, maxmsb.toUInt(),
                                                   getFourstateExpressionValue(lsbp, true))};
            }
            lsbp = getFourstateExpressionValue(lsbp, true);
        } else {
            if (!VN_IS(lsbp,
                       NodeVarRef) /*&& !VN_IS(lsbp, Const)*/) {  // Not being a Const is
                                                                  // guaranteed by logic above - if
                                                                  // lsbp is a AstConst then it is
                                                                  // either statically inside or
                                                                  // outside range
                const auto pair = m_dynamicSelLsbTmpVarps.emplace(selp, nullptr);
                if (pair.second) {
                    pair.first->second = createTmp(lsbp);
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, pair.first->second, VAccess::WRITE},
                                      lsbp->cloneTree(false)});
                }
                lsbp = new AstVarRef{flp, pair.first->second, VAccess::READ};
            } else {
                lsbp = lsbp->cloneTree(false);
            }
            conditionp = newIndexOutOfRange(flp, maxmsb.toUInt(), lsbp->cloneTree(false));
        }
        // Keep the select itself memory-safe, even if a later optimization extracts the selected
        // value from the result conditional.  This happens for shared DFG expressions: evaluating
        // the raw select before conditionp would otherwise index generated wide-word arrays with
        // the value plane of an X or out-of-range index.  The outer conditional still supplies the
        // IEEE-required all-X/all-zero result; this inner conditional only clamps the physical C++
        // access to bit zero.
        newp->lsbp(new AstCond{flp, conditionp->cloneTree(false), createZeroOrOnesp(lsbp), lsbp});
        return new AstCond{flp, conditionp, createZeroOrOnesp(selp, !defaultsToZero), newp};
    }

    AstNodeExpr* newArraySelInvalid(AstArraySel* const selp, AstNodeExpr* const indexValuep) {
        FileLine* const flp = selp->fileline();
        const AstNodeArrayDType* const arrayDTypep
            = VN_AS(selp->fromp()->dtypep()->skipRefp(), NodeArrayDType);
        const int elements = arrayDTypep->elementsConst();
        AstNodeExpr* invalidp = newIndexOutOfRange(flp, static_cast<uint32_t>(elements - 1),
                                                   indexValuep->cloneTree(false));
        if (isFourstate(selp->bitp())) {
            invalidp = new AstOr{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(selp->bitp(), true)}, invalidp};
        }
        if (const AstArraySel* const parentp = VN_CAST(selp->fromp(), ArraySel)) {
            const auto parentIt = m_arraySelInvalidps.find(parentp);
            if (parentIt != m_arraySelInvalidps.end()) {
                invalidp = new AstOr{flp, parentIt->second->cloneTree(false), invalidp};
            }
        }
        return invalidp;
    }

    AstNodeExpr* lowerFourstateArrayIndex(AstArraySel* const selp) {
        UASSERT_OBJ(isFourstate(selp->bitp()), selp, "Expected a four-state array index");
        AstNodeExpr* const indexValuep = getFourstateExpressionValue(selp->bitp(), true);
        AstNodeExpr* const invalidp = newArraySelInvalid(selp, indexValuep);
        pushDeletep(selp->bitp()->unlinkFrBack());
        selp->bitp(indexValuep);
        setArraySelpHandled(selp);
        setTwostate(selp);
        return invalidp;
    }

    // A guarded read keeps the element's nonintegral type. In particular, an event
    // reference is not a one-bit integer even though its packed width is one.
    static AstNodeExpr* newArraySelectDefault(const AstNodeExpr* const exprp, const bool ones) {
        AstNodeExpr* const resultp = V3Unknown::newArrayDefault(
            exprp->fileline(), exprp->dtypep(),
            ones ? V3Unknown::DefaultKind::ONES : V3Unknown::DefaultKind::ZERO);
        setFourstate(resultp, false);
        return resultp;
    }

    AstNodeExpr* getFourstateExpressionArraySelHandler(AstArraySel* const selp,
                                                       AstNodeExpr* const arrayp,
                                                       const bool defaultsToZero = false) {
        FileLine* const flp = selp->fileline();
        const AstNodeArrayDType* const arrayDTypep
            = VN_AS(selp->fromp()->dtypep()->skipRefp(), NodeArrayDType);
        const int elements = arrayDTypep->elementsConst();
        AstNodeExpr* indexp = selp->bitp();

        const AstConst* const constp = VN_CAST(indexp, Const);
        if (constp && !constp->num().isAnyXZ() && constp->toSInt() >= 0
            && constp->toSInt() < elements) {
            AstArraySel* const selectedp
                = new AstArraySel{flp, arrayp, indexp->cloneTree(false)};
            selectedp->dtypep(twoStatePlaneDType(selp->dtypep()));
            return selectedp;
        }

        // A non-trivial index expression must execute once, not once for each A/B plane.
        if (!(VN_IS(indexp, NodeVarRef) || VN_IS(indexp, Const))) {
            const auto pair = m_dynamicArrayIndexTmpVarps.emplace(selp, nullptr);
            if (pair.second) {
                pair.first->second = createTmp(indexp);
                addPrecalculation(
                    new AstAssign{flp, new AstVarRef{flp, pair.first->second, VAccess::WRITE},
                                  isFourstate(indexp) ? getFourstateExpressionValue(indexp, false)
                                                      : indexp->cloneTree(false)});
            }
            indexp = new AstVarRef{flp, pair.first->second, VAccess::READ};
        } else if (isFourstate(indexp)) {
            indexp = getFourstateExpressionValue(indexp, true);
        } else {
            indexp = indexp->cloneTree(false);
        }

        AstNodeExpr* invalidp = nullptr;
        const auto invalidIt = m_arraySelInvalidps.find(selp);
        if (invalidIt != m_arraySelInvalidps.end()) {
            invalidp = invalidIt->second->cloneTree(false);
        } else {
            AstNodeExpr* const combinedInvalidp = newArraySelInvalid(selp, indexp);
            m_arraySelInvalidps.emplace(selp, combinedInvalidp);
            pushDeletep(combinedInvalidp);
            invalidp = combinedInvalidp->cloneTree(false);
        }
        AstNodeExpr* const selectedp = new AstArraySel{flp, arrayp, indexp->cloneTree(false)};
        selectedp->dtypep(twoStatePlaneDType(selp->dtypep()));

        const AstNodeDType* const selectedDTypep = selp->dtypep()->skipRefp();
        if (selectedDTypep->isAggregateType() && !selectedDTypep->isIntegralOrPacked()
            && (m_deferAggregateDefault || selp->isLValue())) {
            // A container method or an assignment must retain the original receiver.
            // Its outer method/statement guard supplies the invalid-index behavior.
            pushDeletep(invalidp);
            return selectedp;
        }
        // Construct the default in the selected A/B plane's normalized type.
        AstCond* const resultp
            = new AstCond{flp, invalidp, newArraySelectDefault(selectedp, !defaultsToZero), selectedp};
        resultp->dtypeFrom(selectedp);
        return resultp;
    }

    AstNodeExpr* getFourstateExpressionAssocSelHandler(AstAssocSel* const selp,
                                                       const bool xzPlane) {
        FileLine* const flp = selp->fileline();
        AstNodeExpr* const keyp = getSharedContainerArgument(selp->bitp());
        AstAssocSel* const selectedp
            = new AstAssocSel{flp,
                              xzPlane ? getFourstateExpressionXZ(selp->fromp(), false)
                                      : getFourstateExpressionValue(selp->fromp(), false),
                              keyp};
        selectedp->dtypep(twoStatePlaneDType(selp->dtypep()));
        if (!isFourstate(selp->bitp())) return selectedp;
        AstCMethodHard* const defaultp = new AstCMethodHard{
            flp, selectedp->fromp()->cloneTree(false), VCMethod::ARRAY_AT_DEFAULT};
        defaultp->dtypep(selectedp->dtypep());
        return new AstCond{flp, new AstRedOr{flp, getFourstateExpressionXZ(selp->bitp(), true)},
                           defaultp, selectedp};
    }

    AstNodeExpr* getSharedContainerArgument(AstNodeExpr* const exprp) {
        if (isFourstate(exprp)) return getTwoStateCast(exprp);
        if (exprp->isPure()) return exprp->cloneTree(false);
        const auto pair = m_containerArgTmpVarps.emplace(exprp, nullptr);
        if (pair.second) {
            pair.first->second = createTypedTmp(exprp);
            addPrecalculation(
                new AstAssign{exprp->fileline(),
                              new AstVarRef{exprp->fileline(), pair.first->second, VAccess::WRITE},
                              exprp->cloneTree(false)});
        }
        return new AstVarRef{exprp->fileline(), pair.first->second, VAccess::READ};
    }

    AstNodeExpr* newFourstateContainerIndexSelect(FileLine* const flp, AstNodeExpr* const fromp,
                                                  AstNodeExpr* const indexp,
                                                  AstNodeDType* const dtypep) {
        if (VN_IS(fromp->dtypep()->skipRefp(), NodeArrayDType)) {
            AstArraySel* const selectedp = new AstArraySel{flp, fromp, indexp};
            selectedp->dtypep(dtypep);
            return selectedp;
        }
        AstCMethodHard* const selectedp
            = new AstCMethodHard{flp, fromp, VCMethod::ARRAY_AT, indexp};
        selectedp->dtypep(dtypep);
        return selectedp;
    }

    AstNodeExpr* getFourstateContainerReceiver(AstNodeExpr* const receiverp,
                                                 const bool xzPlane) {
        VL_RESTORER(m_deferAggregateDefault);
        m_deferAggregateDefault = true;
        return xzPlane ? getFourstateExpressionXZ(receiverp, false)
                       : getFourstateExpressionValue(receiverp, false);
    }

    AstNodeExpr* newFourstateFilterLambdaPlane(AstLambdaArgRef* const nodep, const bool xzPlane) {
        UASSERT_OBJ(m_filterPredicateMethodp && m_filterPredicateWithp, nodep,
                    "Four-state lambda reference outside a container filter predicate");
        UASSERT_OBJ(!nodep->index()
                        && nodep->name() == m_filterPredicateWithp->valueArgRefp()->name(),
                    nodep, "Unexpected lambda reference in a container filter predicate");
        AstNodeExpr* const selectedp = newFourstateContainerIndexSelect(
            nodep->fileline(),
            getFourstateContainerReceiver(m_filterPredicateMethodp->fromp(), xzPlane),
            m_filterPredicateWithp->indexArgRefp()->cloneTree(false),
            twoStatePlaneDType(nodep->dtypep()));
        FourstateLogicTypePropagator{selectedp};
        return selectedp;
    }

    AstCMethodHard* newFourstateContainerFilterPlane(AstCMethodHard* const methodp,
                                                     const bool xzPlane) {
        FileLine* const flp = methodp->fileline();
        const auto pair = m_containerFilterIndexTmpVarps.emplace(methodp, nullptr);
        if (pair.second) {
            AstCMethodHard* const indicesp = methodp->cloneTree(false);
            pushDeletep(indicesp->fromp()->unlinkFrBack());
            if (indicesp->pinsp()) pushDeletep(indicesp->pinsp()->unlinkFrBackWithNext());
            indicesp->fromp(getFourstateContainerReceiver(methodp->fromp(), false));
            indicesp->method(fourstateContainerFilterIndexMethod(methodp->method()));

            // A bare unique() has an implicit identity key.  Materialize that key so it can be
            // widened below to include both four-state planes before unique_index() compares it.
            if (!indicesp->withp()) {
                UASSERT_OBJ(methodp->method() == VCMethod::ARRAY_UNIQUE, methodp,
                            "Four-state container selection unexpectedly lacks a with clause");
                AstLambdaArgRef* const indexp
                    = new AstLambdaArgRef{flp, "__Vfourstate_unique_index", true};
                indexp->dtypep(methodp->findUInt32DType());
                AstLambdaArgRef* const valuep
                    = new AstLambdaArgRef{flp, "__Vfourstate_unique_value", false};
                valuep->dtypep(methodp->fromp()->dtypep()->subDTypep());
                AstWith* const withp
                    = new AstWith{flp, indexp, valuep, valuep->cloneTree(false)};
                withp->dtypep(valuep->dtypep());
                indicesp->withp(withp);
            }

            AstNodeDType* const indexDTypep = indicesp->withp()->indexArgRefp()->dtypep();
            AstQueueDType* const indexQueueDTypep = new AstQueueDType{flp, indexDTypep, nullptr};
            v3Global.rootp()->typeTablep()->addTypesp(indexQueueDTypep);
            indicesp->dtypep(indexQueueDTypep);

            {
                VL_RESTORER(m_filterPredicateMethodp);
                VL_RESTORER(m_filterPredicateWithp);
                m_filterPredicateMethodp = methodp;
                m_filterPredicateWithp = indicesp->withp();
                AstNode* precalculationsp = nullptr;
                VL_RESTORER(m_expressionPrecalculationpp);
                m_expressionPrecalculationpp = &precalculationsp;
                AstNodeExpr* const predicatep = VN_AS(indicesp->withp()->exprp(), NodeExpr);
                FourstateLogicTypePropagator{predicatep, indicesp->withp()};
                if (isFourstate(predicatep)) {
                    AstNodeExpr* const loweredp
                        = methodp->method() == VCMethod::ARRAY_UNIQUE
                              ? static_cast<AstNodeExpr*>(new AstConcat{
                                    flp, getFourstateExpressionXZ(predicatep, false),
                                    getFourstateExpressionValue(predicatep, false)})
                              : getTruthExpr(predicatep);
                    FourstateLogicTypePropagator{loweredp};
                    predicatep->replaceWith(loweredp);
                    pushDeletep(predicatep);
                    indicesp->withp()->dtypep(loweredp->dtypep());
                } else {
                    iterate(predicatep);
                }
                if (precalculationsp) {
                    AstNodeExpr* const resultp
                        = VN_AS(indicesp->withp()->exprp()->unlinkFrBack(), NodeExpr);
                    indicesp->withp()->addExprp(
                        new AstExprStmt{flp, precalculationsp, resultp});
                }
            }
            indicesp->withp()->valueArgRefp()->dtypep(
                twoStatePlaneDType(indicesp->withp()->valueArgRefp()->dtypep()));
            FourstateLogicTypePropagator{indicesp};

            pair.first->second = createTypedTmp(indicesp);
            addPrecalculation(new AstAssign{
                flp, new AstVarRef{flp, pair.first->second, VAccess::WRITE}, indicesp});
        }

        AstLambdaArgRef* const mapIndexp
            = new AstLambdaArgRef{flp, "__Vfourstate_filter_index", true};
        mapIndexp->dtypep(methodp->findUInt32DType());
        AstLambdaArgRef* const mapValuep
            = new AstLambdaArgRef{flp, "__Vfourstate_filter_value", false};
        mapValuep->dtypep(pair.first->second->dtypep()->subDTypep());

        AstNodeExpr* const selectedp = newFourstateContainerIndexSelect(
            flp,
            getFourstateContainerReceiver(methodp->fromp(), xzPlane),
            mapValuep->cloneTree(false), twoStatePlaneDType(methodp->dtypep()->subDTypep()));

        AstWith* const mapWithp = new AstWith{flp, mapIndexp, mapValuep, selectedp};
        mapWithp->dtypep(selectedp->dtypep());
        AstCMethodHard* const resultp = new AstCMethodHard{
            flp, new AstVarRef{flp, pair.first->second, VAccess::READ}, VCMethod::ARRAY_MAP};
        resultp->withp(mapWithp);
        resultp->dtypep(twoStatePlaneDType(methodp->dtypep()));
        FourstateLogicTypePropagator{resultp};
        return resultp;
    }

    AstCMethodHard* newFourstateContainerMethodPlane(AstCMethodHard* const methodp,
                                                     const bool xzPlane) {
        if (isFourstateContainerFilterMethod(methodp->method())) {
            return newFourstateContainerFilterPlane(methodp, xzPlane);
        }
        AstCMethodHard* const newp = methodp->cloneTree(false);
        pushDeletep(newp->fromp()->unlinkFrBack());
        if (newp->pinsp()) pushDeletep(newp->pinsp()->unlinkFrBackWithNext());
        newp->fromp(getFourstateContainerReceiver(methodp->fromp(), xzPlane));

        size_t index = 0;
        const bool sampleQueue = VN_IS(methodp->fromp()->dtypep()->skipRefp(), SampleQueueDType);
        for (AstNodeExpr* pinp = methodp->pinsp(); pinp;
             pinp = VN_CAST(pinp->nextp(), NodeExpr), ++index) {
            const bool payload
                = (isFourstateContainerPushMethod(methodp->method())
                   && (!sampleQueue || index == 1))
                  || (sampleQueue && methodp->method() == VCMethod::DYN_POP && index == 2)
                  || (methodp->method() == VCMethod::DYN_INSERT && index == 1)
                  || (methodp->method() == VCMethod::DYN_RENEW_COPY && index == 1)
                  || (isFourstateContainerSliceAssignMethod(methodp->method()) && index == 2);
            AstNodeExpr* const argp = payload
                                          ? (xzPlane ? getFourstateExpressionXZ(pinp, false)
                                                     : getFourstateExpressionValue(pinp, false))
                                          : getSharedContainerArgument(pinp);
            newp->addPinsp(argp);
        }
        if (isFourstateContainerMutationMethod(methodp->method())
            && !isFourstateContainerPopMethod(methodp->method())) {
            newp->dtypeSetVoid();
        } else if (needsSplitting(methodp->dtypep())) {
            newp->dtypep(twoStatePlaneDType(methodp->dtypep()));
        }
        FourstateLogicTypePropagator{newp};
        return newp;
    }

    AstNodeExpr* newFourstateContainerMethodExpressionPlane(AstCMethodHard* const methodp,
                                                            const bool xzPlane) {
        AstCMethodHard* const resultp = newFourstateContainerMethodPlane(methodp, xzPlane);
        // Mutating void methods are already guarded as statements before their value and X/Z
        // planes are lowered.  Wrapping one in AstCond gives the conditional a scalar fallback
        // and later changes the method from void to that scalar type.
        if (VN_IS(resultp->dtypep()->skipRefp(), VoidDType)) return resultp;
        const AstArraySel* const selp = VN_CAST(methodp->fromp(), ArraySel);
        if (!selp) return resultp;
        const auto invalidIt = m_arraySelInvalidps.find(selp);
        if (invalidIt == m_arraySelInvalidps.end()) return resultp;
        AstCond* const guardedp
            = new AstCond{methodp->fileline(), invalidIt->second->cloneTree(false),
                          createZeroOrOnesp(methodp, true), resultp};
        guardedp->dtypep(twoStatePlaneDType(methodp->dtypep()));
        FourstateLogicTypePropagator{guardedp};
        return guardedp;
    }

    // Base visitor for Value and XZ visitor, contains some common functionalities
    class FourstateExpressionVisitor VL_NOT_FINAL : public VNVisitor {
    protected:
        FourstateVisitor& m_fourstateVisitor;  // Reference to the FourstateVisitor
        AstNodeExpr* m_resultp = nullptr;  // Result of a call to get()

    private:
        bool m_noTmp = false;  // Do not put result into temporary variable
        bool m_enforceTmp = false;  // Enforce putting expression into temporary variable

        virtual AstNodeExpr* getCache(const AstNodeExpr* keyp) = 0;
        virtual void setCache(AstNodeExpr* keyp, AstNodeExpr* valuep) = 0;

    protected:
        void noTmp() { m_noTmp = true; }
        void enforceTmp() { m_enforceTmp = true; }

        void addPrecalculation(AstNode* const nodep) {
            m_fourstateVisitor.addPrecalculation(nodep);
        }
        void fourstateExpressionFuncRefHandler(AstNodeFTaskRef* const funcRefp) {
            // Its ok to use this instead of output since we only need width which is the same
            AstVar* const functionReturnVarp = VN_AS(VN_AS(funcRefp->taskp(), Func)->fvarp(), Var);
            AstVar* const resultValuep = m_fourstateVisitor.createTmp(functionReturnVarp);
            AstVar* const resultXzp = m_fourstateVisitor.createTmp(functionReturnVarp);
            AstNodeFTaskRef* const newCallp = funcRefp->cloneTree(false);
            UASSERT_OBJ(!isFTaskRefHandled(newCallp), funcRefp,
                        "Trying to handle already handled four-state function call");
            setFTaskRefHandled(newCallp);
            if (newCallp->argsp()) pushDeletep(newCallp->argsp()->unlinkFrBackWithNext());
            FileLine* const flp = funcRefp->fileline();
            std::vector<AstAssign*> copyOutps;
            {
                size_t argIdx = 0;
                const FTaskPortsHelper& ftaskPortsHelper
                    = m_fourstateVisitor.getFTaskPortHelper(funcRefp->taskp());
                for (AstArg* argp = funcRefp->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
                    AstVar* const varp = ftaskPortsHelper.getArgPortVar(argp->name(), argIdx);
                    ++argIdx;
                    const bool copiesOut = varp->direction() == VDirection::OUTPUT
                                           || varp->direction() == VDirection::INOUT;
                    if (needsSplitting(varp->dtypep())) {
                        newCallp->addArgsp(new AstArg{
                            flp, "", getFourstateExpressionValue(argp->exprp(), false)});
                        AstNodeExpr* xzp = nullptr;
                        if (!isFourstate(argp->exprp()) && varp->direction().isWritable()) {
                            AstVar* const discardp = m_fourstateVisitor.createTmp(varp);
                            AstVarRef* const discardWritep
                                = new AstVarRef{flp, discardp, VAccess::WRITE};
                            addPrecalculation(new AstAssign{flp, discardWritep,
                                                            createZeroOrOnesp(discardWritep)});
                            xzp = new AstVarRef{flp, discardp, VAccess::READWRITE};
                        } else {
                            xzp = getFourstateExpressionXZ(argp->exprp(), false);
                        }
                        newCallp->addArgsp(new AstArg{flp, "", xzp});
                    } else if (copiesOut
                               && (isFourstate(argp->exprp())
                                   || hasFourstateInSubtree(argp->exprp()))) {
                        // A cast is an rvalue and cannot be used for an output/inout formal.
                        // Use a two-state value-result temporary so inout copy-in applies the
                        // normal A&~B conversion, while copy-out updates the value plane and
                        // clears the X/Z plane of the four-state actual.
                        AstVar* const tmpp = m_fourstateVisitor.createTmp(varp);
                        AstNodeExpr* const actualp = argp->exprp()->unlinkFrBack();
                        // Clone the writeback target before copy-in generation caches read-plane
                        // expressions on actualp.  Cloning afterwards would copy those read-only
                        // caches and turn the eventual assignment LHS back into an rvalue.
                        AstNodeExpr* const outputActualp = actualp->cloneTree(false);
                        if (varp->direction() == VDirection::INOUT) {
                            AstNodeExpr* const copyInRhsp
                                = isFourstate(actualp)
                                      ? m_fourstateVisitor.getTwoStateCast(actualp)
                                      : actualp->cloneTree(false);
                            AstAssign* const copyInp = new AstAssign{
                                flp, new AstVarRef{flp, tmpp, VAccess::WRITE}, copyInRhsp};
                            V3LinkLValue::linkLValueSet(copyInp->rhsp(), false);
                            addPrecalculation(copyInp);
                            m_fourstateVisitor.iterate(copyInp);
                        }
                        const VAccess access = varp->direction() == VDirection::INOUT
                                                   ? VAccess::READWRITE
                                                   : VAccess::WRITE;
                        newCallp->addArgsp(new AstArg{flp, "", new AstVarRef{flp, tmpp, access}});
                        AstAssign* const copyOutp = new AstAssign{
                            flp, outputActualp, new AstVarRef{flp, tmpp, VAccess::READ}};
                        V3LinkLValue::linkLValueSet(copyOutp->lhsp(), true);
                        copyOutps.push_back(copyOutp);
                        // The original call is retained only as the expression-cache key.  Its
                        // side effects have moved to newCallp, so keep later traversal away from
                        // the stale writable actual (notably an array selection with an X/Z
                        // index).
                        argp->exprp(new AstVarRef{flp, tmpp, VAccess::READ});
                        m_fourstateVisitor.pushDeletep(actualp);
                    } else if (isFourstate(argp->exprp())) {
                        newCallp->addArgsp(new AstArg{
                            flp, "", m_fourstateVisitor.getTwoStateCast(argp->exprp())});
                    } else {
                        newCallp->addArgsp(argp->cloneTree(false));
                    }
                }
            }
            AstVarRef* const resultValueRefp = new AstVarRef{flp, resultValuep, VAccess::WRITE};
            AstVarRef* const resultXzRefp = new AstVarRef{flp, resultXzp, VAccess::WRITE};
            setFourstate(resultValueRefp, false);
            setFourstate(resultXzRefp, false);
            {
                std::string resultName = funcRefp->taskp()->fvarp()->name();
                AstArg* const resultValueArgp
                    = new AstArg{flp, resultName + FOURSTATE_VALUE_SUFFIX, resultValueRefp};
                AstArg* const resultXZArgp
                    = new AstArg{flp, std::move(resultName) + FOURSTATE_XZ_SUFFIX, resultXzRefp};
                newCallp->addArgsp(resultValueArgp);
                newCallp->addArgsp(resultXZArgp);
            }
            AstStmtExpr* const newStmtExprp = new AstStmtExpr{flp, newCallp};
            addPrecalculation(newStmtExprp);
            for (AstAssign* const copyOutp : copyOutps) {
                addPrecalculation(copyOutp);
                m_fourstateVisitor.iterate(copyOutp);
            }
            AstVarRef* const varRefValuep = new AstVarRef{flp, resultValuep, VAccess::READ};
            AstVarRef* const varRefXzp = new AstVarRef{flp, resultXzp, VAccess::READ};
            pushDeletep(varRefValuep);
            pushDeletep(varRefXzp);
            setExprValuep(funcRefp, varRefValuep);
            setExprXZp(funcRefp, varRefXzp);
        }
        class BranchSafetyVisitor final : public VNVisitor {
            bool m_requiresBranch = false;
            void visit(AstNode* nodep) override {
                // Only conditional nodes use this cache; other user3 slots hold handled flags.
                if (VN_IS(nodep, Cond) && nodep->user3()) {
                    m_requiresBranch |= nodep->user3() == 2;
                    return;
                }
                bool requiresBranch = false;
                {
                    VL_RESTORER(m_requiresBranch);
                    m_requiresBranch = VN_IS(nodep, NodeFTaskRef) || VN_IS(nodep, NodeCCall)
                                       || VN_IS(nodep, CMethodHard);
                    if (const AstMemberSel* const memberp = VN_CAST(nodep, MemberSel)) {
                        const AstNodeDType* const fromp = memberp->fromp()->dtypep()->skipRefp();
                        m_requiresBranch |= VN_IS(fromp, ClassRefDType)
                                            || VN_IS(fromp, IfaceRefDType);
                    }
                    iterateChildren(nodep);
                    requiresBranch = m_requiresBranch;
                }
                if (VN_IS(nodep, Cond)) nodep->user3(requiresBranch ? 2 : 1);
                m_requiresBranch |= requiresBranch;
            }

        public:
            explicit BranchSafetyVisitor(AstNodeExpr* exprp) { iterate(exprp); }
            bool requiresBranch() const { return m_requiresBranch; }
        };

        void lowerConditionalArm(AstNodeExpr* const armp, AstIf* const ifp,
                                 AstVar* const valuep, AstVar* const xzp) {
            FileLine* const flp = armp->fileline();
            StatementPlaceHolder placeholder{m_fourstateVisitor, flp};
            ifp->addThensp(placeholder.stmtp());
            TmpVarsReleaser releaser{m_fourstateVisitor};
            addPrecalculation(new AstAssign{
                flp, new AstVarRef{flp, valuep, VAccess::WRITE},
                getFourstateExpressionValue(armp, false)});
            addPrecalculation(new AstAssign{
                flp, new AstVarRef{flp, xzp, VAccess::WRITE},
                getFourstateExpressionXZ(armp, false)});
        }

        void lowerBranchLocalConditional(AstCond* const condp) {
            // A pure dereference can still trap, and must not be speculated out of its arm.
            // Lower each arm once, including nested conditionals. Only an unknown condition
            // evaluates both arms; its merge reuses their saved planes without cloning either.
            FileLine* const flp = condp->fileline();
            AstVar* const conditionValuep = m_fourstateVisitor.createTmp(condp->condp());
            AstVar* const conditionXZp = m_fourstateVisitor.createTmp(condp->condp());
            AstVar* const thenValuep = m_fourstateVisitor.createTmp(condp);
            AstVar* const thenXZp = m_fourstateVisitor.createTmp(condp);
            AstVar* const elseValuep = m_fourstateVisitor.createTmp(condp);
            AstVar* const elseXZp = m_fourstateVisitor.createTmp(condp);
            AstVar* const resultValuep = m_fourstateVisitor.createTmp(condp);
            AstVar* const resultXZp = m_fourstateVisitor.createTmp(condp);
            AstVar* const differentp = m_fourstateVisitor.createTmp(condp);
            addPrecalculation(new AstAssign{
                flp, new AstVarRef{flp, conditionValuep, VAccess::WRITE},
                getFourstateExpressionValue(condp->condp(), false)});
            addPrecalculation(new AstAssign{
                flp, new AstVarRef{flp, conditionXZp, VAccess::WRITE},
                getFourstateExpressionXZ(condp->condp(), false)});
            AstIf* const thenp = new AstIf{
                flp, new AstLogOr{flp, new AstVarRef{flp, conditionXZp, VAccess::READ},
                                 new AstVarRef{flp, conditionValuep, VAccess::READ}}};
            lowerConditionalArm(condp->thenp(), thenp, thenValuep, thenXZp);
            addPrecalculation(thenp);
            AstIf* const elsep = new AstIf{
                flp, new AstLogOr{
                         flp, new AstVarRef{flp, conditionXZp, VAccess::READ},
                         new AstLogNot{flp, new AstVarRef{flp, conditionValuep, VAccess::READ}}}};
            lowerConditionalArm(condp->elsep(), elsep, elseValuep, elseXZp);
            addPrecalculation(elsep);
            AstIf* const mergep
                = new AstIf{flp, new AstVarRef{flp, conditionXZp, VAccess::READ}};
            mergep->addThensp(new AstAssign{
                flp, new AstVarRef{flp, differentp, VAccess::WRITE},
                new AstOr{flp,
                          new AstXor{flp, new AstVarRef{flp, thenValuep, VAccess::READ},
                                     new AstVarRef{flp, elseValuep, VAccess::READ}},
                          new AstXor{flp, new AstVarRef{flp, thenXZp, VAccess::READ},
                                     new AstVarRef{flp, elseXZp, VAccess::READ}}}});
            mergep->addThensp(new AstAssign{
                flp, new AstVarRef{flp, resultValuep, VAccess::WRITE},
                new AstOr{flp, new AstVarRef{flp, thenValuep, VAccess::READ},
                          new AstVarRef{flp, differentp, VAccess::READ}}});
            mergep->addThensp(new AstAssign{
                flp, new AstVarRef{flp, resultXZp, VAccess::WRITE},
                new AstOr{flp, new AstVarRef{flp, thenXZp, VAccess::READ},
                          new AstVarRef{flp, differentp, VAccess::READ}}});
            AstIf* const selectp
                = new AstIf{flp, new AstVarRef{flp, conditionValuep, VAccess::READ}};
            selectp->addThensp(new AstAssign{
                flp, new AstVarRef{flp, resultValuep, VAccess::WRITE},
                new AstVarRef{flp, thenValuep, VAccess::READ}});
            selectp->addThensp(new AstAssign{
                flp, new AstVarRef{flp, resultXZp, VAccess::WRITE},
                new AstVarRef{flp, thenXZp, VAccess::READ}});
            selectp->addElsesp(new AstAssign{
                flp, new AstVarRef{flp, resultValuep, VAccess::WRITE},
                new AstVarRef{flp, elseValuep, VAccess::READ}});
            selectp->addElsesp(new AstAssign{
                flp, new AstVarRef{flp, resultXZp, VAccess::WRITE},
                new AstVarRef{flp, elseXZp, VAccess::READ}});
            mergep->addElsesp(selectp);
            addPrecalculation(mergep);
            AstVarRef* const resultValueRefp = new AstVarRef{flp, resultValuep, VAccess::READ};
            AstVarRef* const resultXZRefp = new AstVarRef{flp, resultXZp, VAccess::READ};
            pushDeletep(resultValueRefp);
            pushDeletep(resultXZRefp);
            setExprValuep(condp, resultValueRefp);
            setExprXZp(condp, resultXZRefp);
        }

        void fourstateExpressionCondHandler(AstCond* const condp) {
            // a ? b : c
            // if (a.xz) {
            //   different    = (b.value ^ c.value) | (b.xz ^ c.xz);
            //   resultValuep = different | b.value;
            //   resultXzp    = different | b.xz;
            //   // Equal four-state bits are preserved; differing bits become X (value=xz=1).
            // } else if (a.value) {
            //   resultValuep = b.value;
            //   resultXzp    = b.xz;
            // } else {
            //   resultValuep = c.value;
            //   resultXzp    = c.xz;
            // }
            // In case when `a` is a two-state value first `if` is omitted
            // and its `else` branch is used instead
            UASSERT_OBJ(condp->thenp()->dtypep()->skipRefp()->isIntegralOrPacked(), condp,
                        "This function should only handle conds that result with a integral type");
            UASSERT_OBJ(condp->elsep()->dtypep()->skipRefp()->isIntegralOrPacked(), condp,
                        "This function should only handle conds that result with a integral type");
            FileLine* const flp = condp->fileline();
            // A two-state condition selects exactly one arm, so a pure conditional can stay an
            // expression in each plane. This avoids materializing two module temporaries and an
            // always block for every tri-state enable. Impure conditionals retain the statement
            // lowering below, which evaluates the condition and selected arm exactly once.
            const bool pure = condp->isPure();
            const bool branchLocal
                = pure && (BranchSafetyVisitor{condp->thenp()}.requiresBranch()
                           || BranchSafetyVisitor{condp->elsep()}.requiresBranch());
            if (!isFourstate(condp->condp()) && pure && !branchLocal) {
                AstNodeExpr* const resultValuep
                    = new AstCond{flp, condp->condp()->cloneTree(false),
                                  getFourstateExpressionValue(condp->thenp(), false),
                                  getFourstateExpressionValue(condp->elsep(), false)};
                AstNodeExpr* const resultXzp
                    = new AstCond{flp, condp->condp()->cloneTree(false),
                                  getFourstateExpressionXZ(condp->thenp(), false),
                                  getFourstateExpressionXZ(condp->elsep(), false)};
                pushDeletep(resultValuep);
                pushDeletep(resultXzp);
                setExprValuep(condp, resultValuep);
                setExprXZp(condp, resultXzp);
                return;
            }
            // Lower pure four-state conditionals bottom-up. Re-lowering cloned arms in the
            // unknown and known paths makes a nested conditional tree grow exponentially (a
            // common shape in generated priority encoders). Materialize the two result planes
            // only when this expression is itself nested in another conditional. This bounds
            // nested growth while avoiding two temporaries for every independent conditional in
            // a large flattened design.
            if (isFourstate(condp->condp()) && branchLocal) {
                lowerBranchLocalConditional(condp);
                return;
            }
            if (isFourstate(condp->condp()) && pure) {
                const auto newDifferent = [&]() {
                    return new AstOr{
                        flp,
                        new AstXor{flp, getFourstateExpressionValue(condp->thenp(), false),
                                   getFourstateExpressionValue(condp->elsep(), false)},
                        new AstXor{flp, getFourstateExpressionXZ(condp->thenp(), false),
                                   getFourstateExpressionXZ(condp->elsep(), false)}};
                };
                AstNodeExpr* const resultValuep = new AstCond{
                    flp, getFourstateExpressionXZ(condp->condp()),
                    new AstOr{flp, getFourstateExpressionValue(condp->thenp(), false),
                              newDifferent()},
                    new AstCond{flp, getFourstateExpressionValue(condp->condp()),
                                getFourstateExpressionValue(condp->thenp(), false),
                                getFourstateExpressionValue(condp->elsep(), false)}};
                AstNodeExpr* const resultXzp
                    = new AstCond{flp, getFourstateExpressionXZ(condp->condp()),
                                  new AstOr{flp, getFourstateExpressionXZ(condp->thenp(), false),
                                            newDifferent()},
                                  new AstCond{flp, getFourstateExpressionValue(condp->condp()),
                                              getFourstateExpressionXZ(condp->thenp(), false),
                                              getFourstateExpressionXZ(condp->elsep(), false)}};
                bool nestedInCond = false;
                for (AstNode* parentp = condp->backp(); parentp && !VN_IS(parentp, NodeStmt);
                     parentp = parentp->backp()) {
                    if (VN_IS(parentp, Cond)) {
                        nestedInCond = true;
                        break;
                    }
                }
                if (nestedInCond) {
                    AstVar* const resultValueTmpVarp = m_fourstateVisitor.createTmp(condp);
                    AstVar* const resultXZTmpVarp = m_fourstateVisitor.createTmp(condp);
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                                      resultValuep});
                    addPrecalculation(new AstAssign{
                        flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE}, resultXzp});
                    AstVarRef* const resultValueRefp
                        = new AstVarRef{flp, resultValueTmpVarp, VAccess::READ};
                    AstVarRef* const resultXZRefp
                        = new AstVarRef{flp, resultXZTmpVarp, VAccess::READ};
                    pushDeletep(resultValueRefp);
                    pushDeletep(resultXZRefp);
                    setExprValuep(condp, resultValueRefp);
                    setExprXZp(condp, resultXZRefp);
                } else {
                    pushDeletep(resultValuep);
                    pushDeletep(resultXzp);
                    setExprValuep(condp, resultValuep);
                    setExprXZp(condp, resultXzp);
                }
                return;
            }
            AstVar* const resultValueTmpVarp = m_fourstateVisitor.createTmp(condp->thenp());
            AstVar* const resultXZTmpVarp = m_fourstateVisitor.createTmp(condp->thenp());
            AstIf* ifp = new AstIf{flp, isFourstate(condp->condp())
                                            ? getFourstateExpressionXZ(condp->condp())
                                            : condp->condp()->cloneTree(false)};
            // Those must be here so expr is always evaluated fully in the right place
            AstIf* twoStateIfp = ifp;
            if (isFourstate(condp->condp())) {
                // Condition is X/Z
                AstNodeExpr* conditionValuep = getFourstateExpressionValue(condp->condp());
                AstNodeExpr* const thenCopyp = condp->thenp()->cloneTree(false);
                AstNodeExpr* const elseCopyp = condp->elsep()->cloneTree(false);
                AstVar* const differentTmpVarp = m_fourstateVisitor.createTmp(condp->thenp());
                StatementPlaceHolder thenPlaceholder{m_fourstateVisitor, flp};
                ifp->addThensp(thenPlaceholder.stmtp());
                TmpVarsReleaser tmpVarsReleaser{m_fourstateVisitor};
                ifp->addThensp(new AstAssign{
                    flp, new AstVarRef{flp, differentTmpVarp, VAccess::WRITE},
                    new AstOr{flp,
                              new AstXor{flp, getFourstateExpressionValue(thenCopyp, true),
                                         getFourstateExpressionValue(elseCopyp, false)},
                              new AstXor{flp, getFourstateExpressionXZ(thenCopyp, false),
                                         getFourstateExpressionXZ(elseCopyp, false)}}});
                ifp->addThensp(
                    new AstAssign{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                                  new AstOr{flp, getFourstateExpressionValue(thenCopyp, true),
                                            new AstVarRef{flp, differentTmpVarp, VAccess::READ}}});
                ifp->addThensp(
                    new AstAssign{flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                                  new AstOr{flp, getFourstateExpressionXZ(thenCopyp, false),
                                            new AstVarRef{flp, differentTmpVarp, VAccess::READ}}});
                thenCopyp->deleteTree();
                elseCopyp->deleteTree();
                twoStateIfp = new AstIf{flp, conditionValuep};
                ifp->addElsesp(twoStateIfp);
            }
            {
                // Condition is 1/0
                {
                    // Condition is 1
                    StatementPlaceHolder thenPlaceholder{m_fourstateVisitor, flp};
                    twoStateIfp->addThensp(thenPlaceholder.stmtp());
                    TmpVarsReleaser tmpVarsReleaser{m_fourstateVisitor};
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                                      getFourstateExpressionValue(condp->thenp(), false)});
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                                      getFourstateExpressionXZ(condp->thenp(), false)});
                }
                {
                    // Condition is 0
                    StatementPlaceHolder elsePlaceholder{m_fourstateVisitor, flp};
                    twoStateIfp->addElsesp(elsePlaceholder.stmtp());
                    TmpVarsReleaser tmpVarsReleaser{m_fourstateVisitor};
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                                      getFourstateExpressionValue(condp->elsep(), false)});
                    addPrecalculation(
                        new AstAssign{flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                                      getFourstateExpressionXZ(condp->elsep(), false)});
                }
            }
            addPrecalculation(ifp);
            AstVarRef* const resultValueTmpVarRefp
                = new AstVarRef{flp, resultValueTmpVarp, VAccess::READ};
            AstVarRef* const resultXZTmpVarRefp
                = new AstVarRef{flp, resultXZTmpVarp, VAccess::READ};
            pushDeletep(resultValueTmpVarRefp);
            pushDeletep(resultXZTmpVarRefp);
            setExprValuep(condp, resultValueTmpVarRefp);
            setExprXZp(condp, resultXZTmpVarRefp);
        }
        void fourstateExpressionLogAndHandler(AstLogAnd* const logAndp) {
            FileLine* const flp = logAndp->fileline();
            AstVar* const resultValueTmpVarp = m_fourstateVisitor.createTmp(logAndp);
            AstVar* const resultXZTmpVarp = m_fourstateVisitor.createTmp(logAndp);
            addPrecalculation(new AstAssign{flp,
                                            new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                                            getFourstateExpressionXZ(logAndp->lhsp(), false)});
            addPrecalculation(
                new AstAssign{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                              new AstOr{flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::READ},
                                        getFourstateExpressionValue(logAndp->lhsp(), false)}});
            AstIf* const ifp
                = new AstIf{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::READ}};
            addPrecalculation(ifp);
            {
                // Lhs is non zero
                StatementPlaceHolder placeholderStmt{m_fourstateVisitor, flp};
                ifp->addThensp(placeholderStmt.stmtp());
                TmpVarsReleaser{m_fourstateVisitor};
                addPrecalculation(new AstAssign{
                    flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                    new AstOr{flp, getFourstateExpressionValue(logAndp->rhsp(), false),
                              getFourstateExpressionXZ(logAndp->rhsp())}});
                addPrecalculation(new AstAssign{
                    flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                    new AstLogAnd{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::READ},
                                  new AstOr{flp,
                                            new AstVarRef{flp, resultXZTmpVarp, VAccess::READ},
                                            getFourstateExpressionXZ(logAndp->rhsp())}}});
            }
            AstVarRef* const resultValueTmpVarRefp
                = new AstVarRef{flp, resultValueTmpVarp, VAccess::READ};
            AstVarRef* const resultXZTmpVarRefp
                = new AstVarRef{flp, resultXZTmpVarp, VAccess::READ};
            pushDeletep(resultValueTmpVarRefp);
            pushDeletep(resultXZTmpVarRefp);
            setExprValuep(logAndp, resultValueTmpVarRefp);
            setExprXZp(logAndp, resultXZTmpVarRefp);
        }
        void fourstateExpressionLogOrHandler(AstLogOr* const logOrp) {
            FileLine* const flp = logOrp->fileline();
            AstVar* const resultValueTmpVarp = m_fourstateVisitor.createTmp(logOrp);
            AstVar* const resultXZTmpVarp = m_fourstateVisitor.createTmp(logOrp);
            addPrecalculation(new AstAssign{flp,
                                            new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                                            getFourstateExpressionXZ(logOrp->lhsp(), false)});
            addPrecalculation(new AstAssign{flp,
                                            new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                                            getFourstateExpressionValue(logOrp->lhsp(), false)});
            AstIf* const ifp = new AstIf{
                flp,
                new AstOr{flp,
                          new AstNot{flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::READ}},
                          new AstVarRef{flp, resultXZTmpVarp, VAccess::READ}}};
            addPrecalculation(ifp);
            {
                // Lhs is non one
                StatementPlaceHolder placeholderStmt{m_fourstateVisitor, flp};
                ifp->addThensp(placeholderStmt.stmtp());
                TmpVarsReleaser{m_fourstateVisitor};
                addPrecalculation(new AstAssign{
                    flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::WRITE},
                    new AstOr{flp, getFourstateExpressionValue(logOrp->rhsp()),
                              new AstOr{flp, getFourstateExpressionXZ(logOrp->rhsp()),
                                        new AstVarRef{flp, resultXZTmpVarp, VAccess::READ}}}});
                addPrecalculation(new AstAssign{
                    flp, new AstVarRef{flp, resultXZTmpVarp, VAccess::WRITE},
                    new AstLogAnd{
                        flp, new AstVarRef{flp, resultValueTmpVarp, VAccess::READ},
                        new AstOr{flp,
                                  new AstNot{flp, getFourstateExpressionValue(logOrp->rhsp())},
                                  getFourstateExpressionXZ(logOrp->rhsp())}}});
            }
            AstVarRef* const resultValueTmpVarRefp
                = new AstVarRef{flp, resultValueTmpVarp, VAccess::READ};
            AstVarRef* const resultXZTmpVarRefp
                = new AstVarRef{flp, resultXZTmpVarp, VAccess::READ};
            pushDeletep(resultValueTmpVarRefp);
            pushDeletep(resultXZTmpVarRefp);
            setExprValuep(logOrp, resultValueTmpVarRefp);
            setExprXZp(logOrp, resultXZTmpVarRefp);
        }
        void fourstateExpressionLogNotHandler(AstLogNot* const logNotp) {
            // Logical negation first converts its operand to a one-bit four-state truth value.
            // With the canonical A/B encoding, !0 is 1, !known-nonzero is 0, and !X/!Z is X.
            FileLine* const flp = logNotp->fileline();
            AstNodeExpr* const valuep = getFourstateExpressionValue(logNotp->lhsp());
            AstNodeExpr* const xzp = getFourstateExpressionXZ(logNotp->lhsp());
            AstNodeExpr* const knownTruep = new AstRedOr{
                flp, new AstAnd{flp, valuep, new AstNot{flp, xzp->cloneTree(false)}}};
            AstNodeExpr* const resultValuep = new AstLogNot{flp, knownTruep->cloneTree(false)};
            AstNodeExpr* const resultXzp
                = new AstLogAnd{flp, new AstLogNot{flp, knownTruep}, new AstRedOr{flp, xzp}};
            pushDeletep(resultValuep);
            pushDeletep(resultXzp);
            setExprValuep(logNotp, resultValuep);
            setExprXZp(logNotp, resultXzp);
        }
        void fourstateExpressionExprStmtHandler(AstExprStmt* const exprStmtp) {
            addPrecalculation(exprStmtp->stmtsp()->cloneTree(true));
            AstNodeExpr* const resultValuep
                = getFourstateExpressionValue(exprStmtp->resultp(), false);
            AstNodeExpr* const resultXzp = getFourstateExpressionXZ(exprStmtp->resultp(), false);
            pushDeletep(resultValuep);
            pushDeletep(resultXzp);
            setExprValuep(exprStmtp, resultValuep);
            setExprXZp(exprStmtp, resultXzp);
        }
        AstInitArray* fourstateExpressionInitArray(AstInitArray* const initp, const bool xz) {
            FileLine* const flp = initp->fileline();
            AstNodeExpr* const defaultp
                = !initp->defaultp() ? nullptr
                  : xz               ? getFourstateExpressionXZ(initp->defaultp(), false)
                                     : getFourstateExpressionValue(initp->defaultp(), false);
            AstInitArray* const resultp
                = new AstInitArray{flp, twoStatePlaneDType(initp->dtypep()), defaultp};
            for (const auto& itemr : initp->map()) {
                AstNodeExpr* const valuep
                    = xz ? getFourstateExpressionXZ(itemr.second->valuep(), false)
                         : getFourstateExpressionValue(itemr.second->valuep(), false);
                resultp->addIndexValuep(itemr.first, valuep);
            }
            return resultp;
        }
        AstNodeExpr* fourstateExpressionConsAssoc(AstConsAssoc* const consp, const bool xz) {
            FileLine* const flp = consp->fileline();
            const AstAssocArrayDType* const sourcep
                = VN_AS(consp->dtypep()->skipRefp(), AssocArrayDType);
            AstNodeExpr* defaultp = nullptr;
            if (consp->defaultp()) {
                defaultp = xz ? getFourstateExpressionXZ(consp->defaultp(), false)
                              : getFourstateExpressionValue(consp->defaultp(), false);
            } else {
                V3Number num{flp, sourcep->subDTypep()->width(), 0};
                if (xz) num.setAllBits1();
                defaultp = new AstConst{flp, num};
            }
            AstConsAssoc* const resultp = new AstConsAssoc{flp, defaultp};
            resultp->dtypep(twoStatePlaneDType(consp->dtypep()));
            return resultp;
        }
        AstNodeExpr* fourstateExpressionConsDynArray(AstConsDynArray* const consp,
                                                     const bool xz) {
            const auto planeExprp = [this, xz](AstNodeExpr* const exprp) -> AstNodeExpr* {
                if (!exprp) return nullptr;
                return xz ? getFourstateExpressionXZ(exprp, false)
                          : getFourstateExpressionValue(exprp, false);
            };
            AstConsDynArray* const resultp
                = new AstConsDynArray{consp->fileline(), consp->lhsIsValue(),
                                      planeExprp(consp->lhsp()), consp->rhsIsValue(),
                                      planeExprp(consp->rhsp())};
            resultp->dtypep(twoStatePlaneDType(consp->dtypep()));
            return resultp;
        }
        AstNodeExpr* fourstateExpressionConsQueue(AstConsQueue* const consp, const bool xz) {
            const auto planeExprp = [this, xz](AstNodeExpr* const exprp) -> AstNodeExpr* {
                if (!exprp) return nullptr;
                return xz ? getFourstateExpressionXZ(exprp, false)
                          : getFourstateExpressionValue(exprp, false);
            };
            AstConsQueue* const resultp
                = new AstConsQueue{consp->fileline(), consp->lhsIsValue(),
                                   planeExprp(consp->lhsp()), consp->rhsIsValue(),
                                   planeExprp(consp->rhsp())};
            resultp->dtypep(twoStatePlaneDType(consp->dtypep()));
            return resultp;
        }
        AstNodeExpr* fourstateExpressionSetAssoc(AstSetAssoc* const setp, const bool xz) {
            FileLine* const flp = setp->fileline();
            AstNodeExpr* const containerp = xz ? getFourstateExpressionXZ(setp->lhsp(), false)
                                               : getFourstateExpressionValue(setp->lhsp(), false);
            AstSetAssoc* const resultp = new AstSetAssoc{
                flp, containerp, setp->keyp() ? setp->keyp()->cloneTreePure(false) : nullptr,
                xz ? getFourstateExpressionXZ(setp->valuep(), false)
                   : getFourstateExpressionValue(setp->valuep(), false)};
            resultp->dtypeFrom(containerp);
            return resultp;
        }
        void fourstateExpressionEqualityHandler(AstNodeBiop* const cmpp, const bool neq) {
            FileLine* const flp = cmpp->fileline();
            AstNodeExpr* const lhsValuep = getFourstateExpressionValue(cmpp->lhsp());
            AstNodeExpr* const rhsValuep = getFourstateExpressionValue(cmpp->rhsp());
            AstNodeExpr* const lhsXzp = getFourstateExpressionXZ(cmpp->lhsp());
            AstNodeExpr* const rhsXzp = getFourstateExpressionXZ(cmpp->rhsp());
            AstNodeExpr* const unknownLhsp = lhsXzp->cloneTree(false);
            AstNodeExpr* const unknownRhsp = rhsXzp->cloneTree(false);
            const auto orReducer = [flp](AstNodeExpr* const ap, AstNodeExpr* const bp) {
                return new AstLogOr{flp, ap, bp};
            };
            AstNodeExpr* const knownMismatchp = buildFixedUnpackedQuad(
                lhsValuep, rhsValuep, lhsXzp, rhsXzp,
                [](const AstNodeExpr* const lhsValueLeafp, const AstNodeExpr* const rhsValueLeafp,
                   const AstNodeExpr* const lhsXZLeafp, const AstNodeExpr* const rhsXZLeafp) {
                    FileLine* const leafFlp = lhsValueLeafp->fileline();
                    return new AstRedOr{
                        leafFlp,
                        new AstAnd{
                            leafFlp,
                            new AstXor{leafFlp, const_cast<AstNodeExpr*>(lhsValueLeafp),
                                       const_cast<AstNodeExpr*>(rhsValueLeafp)},
                            new AstNot{leafFlp,
                                       new AstOr{leafFlp, const_cast<AstNodeExpr*>(lhsXZLeafp),
                                                 const_cast<AstNodeExpr*>(rhsXZLeafp)}}}};
                },
                orReducer);
            AstNodeExpr* const anyUnknownp = buildFixedUnpackedPair(
                unknownLhsp, unknownRhsp,
                [](const AstNodeExpr* const lhsLeafp, const AstNodeExpr* const rhsLeafp) {
                    FileLine* const leafFlp = lhsLeafp->fileline();
                    return new AstRedOr{leafFlp,
                                        new AstOr{leafFlp, const_cast<AstNodeExpr*>(lhsLeafp),
                                                  const_cast<AstNodeExpr*>(rhsLeafp)}};
                },
                orReducer);
            if (VN_IS(lhsValuep->dtypep()->skipRefp(), UnpackArrayDType)) {
                pushDeletep(lhsValuep);
                pushDeletep(rhsValuep);
                pushDeletep(lhsXzp);
                pushDeletep(rhsXzp);
                pushDeletep(unknownLhsp);
                pushDeletep(unknownRhsp);
            }

            AstNodeExpr* valuep = nullptr;
            AstNodeExpr* xzp = nullptr;
            if (neq) {
                valuep = new AstOr{flp, knownMismatchp->cloneTree(false),
                                   anyUnknownp->cloneTree(false)};
                xzp = new AstAnd{flp, new AstNot{flp, knownMismatchp}, anyUnknownp};
            } else {
                valuep = new AstNot{flp, knownMismatchp};
                xzp = new AstAnd{flp, valuep->cloneTree(false), anyUnknownp};
            }
            FourstateLogicTypePropagator{valuep};
            FourstateLogicTypePropagator{xzp};
            pushDeletep(valuep);
            pushDeletep(xzp);
            setExprValuep(cmpp, valuep);
            setExprXZp(cmpp, xzp);
        }
        void fourstateExpressionWildEqualityHandler(AstNodeBiop* const cmpp, const bool neq) {
            FileLine* const flp = cmpp->fileline();
            AstNodeExpr* const lhsXzp = getFourstateExpressionXZ(cmpp->lhsp());
            AstNodeExpr* const rhsXzp = getFourstateExpressionXZ(cmpp->rhsp());
            AstNodeExpr* const caredp = new AstNot{flp, rhsXzp->cloneTree(false)};
            AstNodeExpr* const knownMismatchp = new AstRedOr{
                flp,
                new AstAnd{flp,
                           new AstAnd{flp,
                                      new AstXor{flp, getFourstateExpressionValue(cmpp->lhsp()),
                                                 getFourstateExpressionValue(cmpp->rhsp())},
                                      new AstNot{flp, lhsXzp->cloneTree(false)}},
                           caredp}};
            AstNodeExpr* const anyUnknownp
                = new AstRedOr{flp, new AstAnd{flp, lhsXzp, new AstNot{flp, rhsXzp}}};

            AstNodeExpr* valuep = nullptr;
            AstNodeExpr* xzp = nullptr;
            if (neq) {
                valuep = new AstOr{flp, knownMismatchp->cloneTree(false),
                                   anyUnknownp->cloneTree(false)};
                xzp = new AstAnd{flp, new AstNot{flp, knownMismatchp}, anyUnknownp};
            } else {
                valuep = new AstNot{flp, knownMismatchp};
                xzp = new AstAnd{flp, valuep->cloneTree(false), anyUnknownp};
            }
            FourstateLogicTypePropagator{valuep};
            FourstateLogicTypePropagator{xzp};
            pushDeletep(valuep);
            pushDeletep(xzp);
            setExprValuep(cmpp, valuep);
            setExprXZp(cmpp, xzp);
        }
        AstNodeExpr* get(AstNodeExpr* const exprp, bool putIntoTmp = true) {
            if (AstNodeExpr* result = getCache(exprp)) return result->cloneTree(false);
            m_resultp = nullptr;
            VL_RESTORER(m_noTmp);
            VL_RESTORER(m_enforceTmp);
            m_noTmp = false;
            m_enforceTmp = false;
            iterate(exprp);
            UASSERT_OBJ(m_resultp, exprp,
                        "Result shall always be returned - even if it is just a place holder");
            UASSERT_OBJ(!(m_noTmp && m_enforceTmp), exprp,
                        "Expression may not enforce and omit tmp variable at the same time");
            if (m_enforceTmp || (putIntoTmp && !m_noTmp)) {
                FileLine* const flp = exprp->fileline();
                AstVar* const varp = VN_IS(m_resultp->dtypep()->skipRefp(), UnpackArrayDType)
                                         ? m_fourstateVisitor.createTypedTmp(m_resultp)
                                         : m_fourstateVisitor.createTmp(exprp);
                AstVarRef* const varRefp = new AstVarRef{flp, varp, VAccess::WRITE};
                AstAssign* const assignp = new AstAssign{flp, varRefp, m_resultp};
                addPrecalculation(assignp);
                m_resultp = new AstVarRef{flp, varp, VAccess::READ};
                setFourstate(m_resultp, false);
            }
            setCache(exprp, m_resultp);
            return m_resultp;
        }

    public:
        explicit FourstateExpressionVisitor(FourstateVisitor& fourstateVisitor)
            : m_fourstateVisitor{fourstateVisitor} {}
        ~FourstateExpressionVisitor() override = default;

        virtual AstNodeExpr* getFourstateExpressionValue(AstNodeExpr* const exprp,
                                                         bool putIntoTmp = true) {
            return m_fourstateVisitor.m_fourstateGeneratorValueVisitor.getFourstateExpressionValue(
                exprp, putIntoTmp);
        }
        virtual AstNodeExpr* getFourstateExpressionXZ(AstNodeExpr* const exprp,
                                                      const bool putIntoTmp = true) {
            return m_fourstateVisitor.m_fourstateGeneratorXZVisitor.getFourstateExpressionXZ(
                exprp, putIntoTmp);
        }
    };

    // Visitor used to get an expression with a value of a value part of a four-state expression
    // This can be thought as a function - but a Visitor was used to be able to use vtable, create
    // some enclosing namespace and benefit from inheritance
    class FourstateExpressionValueVisitor final : public FourstateExpressionVisitor {

        void visit(AstAnd* const andp) override {
            // (a.value | a.xz) & (b.value | b.xz)
            FileLine* const flp = andp->fileline();
            m_resultp = new AstAnd{flp,
                                   new AstOr{flp, getFourstateExpressionValue(andp->lhsp()),
                                             getFourstateExpressionXZ(andp->lhsp())},
                                   new AstOr{flp, getFourstateExpressionValue(andp->rhsp()),
                                             getFourstateExpressionXZ(andp->rhsp())}};
        }
        void visit(AstOr* const orp) override {
            // a.value | b.value | a.xz | b.xz
            FileLine* const flp = orp->fileline();
            m_resultp = new AstOr{flp,
                                  new AstOr{flp, getFourstateExpressionValue(orp->lhsp()),
                                            getFourstateExpressionValue(orp->rhsp())},
                                  new AstOr{flp, getFourstateExpressionXZ(orp->lhsp()),
                                            getFourstateExpressionXZ(orp->rhsp())}};
        }
        void visit(AstXor* const xorp) override {
            // (a.value ^ b.value) | a.xz | b.xz
            FileLine* const flp = xorp->fileline();
            m_resultp = new AstOr{flp,
                                  new AstXor{flp, getFourstateExpressionValue(xorp->lhsp(), false),
                                             getFourstateExpressionValue(xorp->rhsp(), false)},
                                  getFourstateExpressionXZ(xorp)};
        }
        void visit(AstNot* const notp) override {
            // ~a.value | a.xz
            FileLine* const flp = notp->fileline();
            m_resultp = new AstOr{flp, new AstNot{flp, getFourstateExpressionValue(notp->lhsp())},
                                  getFourstateExpressionXZ(notp->lhsp())};
        }

        template <typename ComparisonOp_T>
        void visitCompare(ComparisonOp_T* const cmpp) {
            // |(a.xz | b.xz) | (a.value op b.value)
            FileLine* const flp = cmpp->fileline();
            m_resultp
                = new AstOr{flp, getFourstateExpressionXZ(cmpp),
                            new ComparisonOp_T{flp, getFourstateExpressionValue(cmpp->lhsp()),
                                               getFourstateExpressionValue(cmpp->rhsp())}};
        }
        void visit(AstEq* const eqp) override {
            fourstateExpressionEqualityHandler(eqp, false);
            noTmp();
            m_resultp = getExprValuep(eqp)->cloneTree(false);
        }
        void visit(AstNeq* const neqp) override {
            fourstateExpressionEqualityHandler(neqp, true);
            noTmp();
            m_resultp = getExprValuep(neqp)->cloneTree(false);
        }
        void visit(AstGt* const gtp) override { visitCompare(gtp); }
        void visit(AstGte* const gtep) override { visitCompare(gtep); }
        void visit(AstLt* const ltp) override { visitCompare(ltp); }
        void visit(AstLte* const ltep) override { visitCompare(ltep); }
        void visit(AstGtS* const gtp) override { visitCompare(gtp); }
        void visit(AstGteS* const gtep) override { visitCompare(gtep); }
        void visit(AstLtS* const ltp) override { visitCompare(ltp); }
        void visit(AstLteS* const ltep) override { visitCompare(ltep); }

        void visit(AstEqWild* const eqWildp) override {
            fourstateExpressionWildEqualityHandler(eqWildp, false);
            noTmp();
            m_resultp = getExprValuep(eqWildp)->cloneTree(false);
        }
        void visit(AstNeqWild* const neqWildp) override {
            fourstateExpressionWildEqualityHandler(neqWildp, true);
            noTmp();
            m_resultp = getExprValuep(neqWildp)->cloneTree(false);
        }
        void visit(AstShiftL* const shiftlp) override {
            // |b.xz ? '1 : (a.value << b.value)
            FileLine* const flp = shiftlp->fileline();
            m_resultp = new AstCond{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftlp->rhsp())},
                createZeroOrOnesp(shiftlp->lhsp(), true),
                new AstShiftL{
                    flp,
                    getFourstateExpressionValue(
                        shiftlp->lhsp(), true /*must be in tmp so it always gets evaluated*/),
                    getFourstateExpressionValue(shiftlp->rhsp())}};
        }
        void visit(AstShiftR* const shiftrp) override {
            // |b.xz ? '1 : (a.value >> b.value)
            FileLine* const flp = shiftrp->fileline();
            m_resultp = new AstCond{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftrp->rhsp())},
                createZeroOrOnesp(shiftrp->lhsp(), true),
                new AstShiftR{
                    flp,
                    getFourstateExpressionValue(
                        shiftrp->lhsp(), true /*must be in tmp so it always gets evaluated*/),
                    getFourstateExpressionValue(shiftrp->rhsp())}};
        }
        void visit(AstShiftRS* const shiftrsp) override {
            // |b.xz ? '1 : (a.value >>> b.value)
            FileLine* const flp = shiftrsp->fileline();
            m_resultp = new AstCond{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftrsp->rhsp())},
                createZeroOrOnesp(shiftrsp->lhsp(), true),
                new AstShiftRS{
                    flp,
                    getFourstateExpressionValue(
                        shiftrsp->lhsp(), true /*must be in tmp so it always gets evaluated*/),
                    getFourstateExpressionValue(shiftrsp->rhsp()), shiftrsp->width()}};
        }
        void visit(AstExtend* const extendp) override {
            FileLine* const flp = extendp->fileline();
            m_resultp = new AstExtend{flp, getFourstateExpressionValue(extendp->lhsp(), false),
                                      extendp->width()};
        }
        void visit(AstExtendS* const extendsp) override {
            FileLine* const flp = extendsp->fileline();
            m_resultp = new AstExtendS{flp, getFourstateExpressionValue(extendsp->lhsp(), false),
                                       extendsp->width()};
        }
        void visit(AstCReset* const cresetp) override {  // LCOV_EXCL_LINE
            cresetp->v3fatalSrc("This shall never be reached - CReset shall never be under "
                                "anything but AstNodeAssign");
        }
        void visit(AstConst* const constp) override {
            noTmp();
            AstConst* const newp = constp->cloneTree(false);
            newp->num().opBitsOneX(constp->num());
            newp->dtypeSetBitUnsized(newp->width(), newp->dtypep()->widthMin(),
                                     newp->dtypep()->numeric());
            m_resultp = newp;
        }
        void visit(AstNodeFTaskRef* const funcp) override {
            fourstateExpressionFuncRefHandler(funcp);
            noTmp();
            m_resultp = getExprValuep(funcp)->cloneTree(false);
        }
        void visit(AstCond* const condp) override {
            fourstateExpressionCondHandler(condp);
            noTmp();
            m_resultp = getExprValuep(condp)->cloneTree(false);
        }
        void visit(AstLogAnd* const logAndp) override {
            fourstateExpressionLogAndHandler(logAndp);
            noTmp();
            m_resultp = getExprValuep(logAndp)->cloneTree(false);
        }
        void visit(AstLogOr* const logOrp) override {
            fourstateExpressionLogOrHandler(logOrp);
            noTmp();
            m_resultp = getExprValuep(logOrp)->cloneTree(false);
        }
        void visit(AstLogNot* const logNotp) override {
            fourstateExpressionLogNotHandler(logNotp);
            noTmp();
            m_resultp = getExprValuep(logNotp)->cloneTree(false);
        }
        void visit(AstSel* const selp) override {
            m_resultp = m_fourstateVisitor.getFourstateExpressionSelHandler(
                selp, getFourstateExpressionValue(selp->fromp(), false), false);
        }
        void visit(AstArraySel* const selp) override {
            m_resultp = m_fourstateVisitor.getFourstateExpressionArraySelHandler(
                selp, getFourstateExpressionValue(selp->fromp(), false));
        }
        void visit(AstSliceSel* const selp) override {
            noTmp();
            AstSliceSel* const newp
                = new AstSliceSel{selp->fileline(),
                                  getFourstateExpressionValue(selp->fromp(), false),
                                  selp->declRange()};
            newp->dtypeFrom(selp);
            setTwostate(newp);
            m_resultp = newp;
        }
        void visit(AstAssocSel* const selp) override {
            m_resultp = m_fourstateVisitor.getFourstateExpressionAssocSelHandler(selp, false);
        }
        void visit(AstCMethodHard* const methodp) override {
            noTmp();
            m_resultp
                = m_fourstateVisitor.newFourstateContainerMethodExpressionPlane(methodp, false);
        }
        void visit(AstLambdaArgRef* const nodep) override {
            noTmp();
            m_resultp = m_fourstateVisitor.newFourstateFilterLambdaPlane(nodep, false);
        }
        void visit(AstInitArray* const initp) override {
            noTmp();
            m_resultp = fourstateExpressionInitArray(initp, false);
        }
        void visit(AstConsAssoc* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsAssoc(consp, false);
        }
        void visit(AstConsDynArray* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsDynArray(consp, false);
        }
        void visit(AstConsQueue* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsQueue(consp, false);
        }
        void visit(AstSetAssoc* const setp) override {
            noTmp();
            m_resultp = fourstateExpressionSetAssoc(setp, false);
        }
        void visit(AstRedAnd* const redAndp) override {
            // &(a.value | a.xz)
            enforceTmp();
            FileLine* const flp = redAndp->fileline();
            m_resultp = new AstRedAnd{
                flp, new AstOr{flp, getFourstateExpressionValue(redAndp->lhsp(), false),
                               getFourstateExpressionXZ(redAndp->lhsp())}};
        }
        void visit(AstRedOr* const redOrp) override {
            // |(a.value | a.xz)
            FileLine* const flp = redOrp->fileline();
            m_resultp
                = new AstRedOr{flp, new AstOr{flp, getFourstateExpressionValue(redOrp->lhsp()),
                                              getFourstateExpressionXZ(redOrp->lhsp())}};
        }
        void visit(AstRedXor* const redXorp) override {
            // |a.xz | ^a.value
            FileLine* const flp = redXorp->fileline();
            m_resultp = new AstOr{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(redXorp->lhsp())},
                new AstRedXor{flp, getFourstateExpressionValue(redXorp->lhsp(), false)}};
        }

        void visit(AstNegate* const negatep) override {
            // Unary arithmetic propagates any X/Z bit to every result bit.
            FileLine* const flp = negatep->fileline();
            m_resultp = new AstCond{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(negatep->lhsp())},
                createZeroOrOnesp(negatep, true),
                new AstNegate{flp, getFourstateExpressionValue(negatep->lhsp(), true)}};
        }

        template <typename Operator_T>
        void getFourstateExpressionArithmeticValue(Operator_T* const biop) {
            // |a.xz || |b.xz ? '1 : (a op b).  Reduce each operand separately because
            // self-determined operands (notably the exponent of **) may have different widths.
            FileLine* const flp = biop->fileline();
            m_resultp = new AstCond{
                flp,
                new AstLogOr{flp, new AstRedOr{flp, getFourstateExpressionXZ(biop->lhsp())},
                             new AstRedOr{flp, getFourstateExpressionXZ(biop->rhsp())}},
                createZeroOrOnesp(biop, true),
                new Operator_T{
                    flp,
                    getFourstateExpressionValue(
                        biop->lhsp(), true /*must be in tmp so it always gets evaluated*/),
                    getFourstateExpressionValue(
                        biop->rhsp(), true /*must be in tmp so it always gets evaluated*/)}};
        }
        void visit(AstAdd* const addp) override { getFourstateExpressionArithmeticValue(addp); }
        void visit(AstSub* const subp) override { getFourstateExpressionArithmeticValue(subp); }
        void visit(AstMul* const mulp) override { getFourstateExpressionArithmeticValue(mulp); }
        void visit(AstMulS* const mulsp) override { getFourstateExpressionArithmeticValue(mulsp); }
        void visit(AstPow* const powp) override { getFourstateExpressionArithmeticValue(powp); }
        void visit(AstPowSS* const powssp) override {
            getFourstateExpressionArithmeticValue(powssp);
        }
        void visit(AstPowSU* const powsup) override {
            getFourstateExpressionArithmeticValue(powsup);
        }
        void visit(AstPowUS* const powusp) override {
            getFourstateExpressionArithmeticValue(powusp);
        }

        template <typename Operator_T>
        void getFourstateExpressionDivValue(Operator_T* const biop) {
            // |(a.xz | b.xz) | ~|b.value ? '1 : (a op b)
            FileLine* const flp = biop->fileline();
            Operator_T* const resultp = new Operator_T{
                flp,
                getFourstateExpressionValue(biop->lhsp(),
                                            true /*must be in tmp so it always gets evaluated*/),
                getFourstateExpressionValue(biop->rhsp(),
                                            true /*must be in tmp so it always gets evaluated*/)};
            setTwostate(resultp);
            m_resultp = new AstCond{
                flp,
                new AstOr{
                    flp,
                    new AstLogOr{flp, new AstRedOr{flp, getFourstateExpressionXZ(biop->lhsp())},
                                 new AstRedOr{flp, getFourstateExpressionXZ(biop->rhsp())}},
                    new AstNot{flp, new AstRedOr{flp, getFourstateExpressionValue(biop->rhsp())}}},
                createZeroOrOnesp(biop, true), resultp};
        }
        void visit(AstDiv* const divp) override { getFourstateExpressionDivValue(divp); }
        void visit(AstDivS* const divsp) override { getFourstateExpressionDivValue(divsp); }
        void visit(AstModDiv* const moddivp) override { getFourstateExpressionDivValue(moddivp); }
        void visit(AstModDivS* const moddivsp) override {
            getFourstateExpressionDivValue(moddivsp);
        }

        void visit(AstConcat* const concatp) override {
            // {a.value, b.value}
            m_resultp = new AstConcat{concatp->fileline(),
                                      getFourstateExpressionValue(concatp->lhsp(), false),
                                      getFourstateExpressionValue(concatp->rhsp(), false)};
        }
        void visit(AstReplicate* const replicatep) override {
            // {count{src.value}}
            // IEEE 1800-2023 11.4.12.1 Replication operator:
            // 'A replication operator (also called a multiple concatenation) is expressed by a
            // concatenation preceded by a non-negative, non-x, and non-z constant expression,
            // called a multiplier'...
            // Because of that `replicatep->countp()` is just cloned
            m_resultp = new AstReplicate{replicatep->fileline(),
                                         getFourstateExpressionValue(replicatep->srcp(), false),
                                         replicatep->countp()->cloneTree(false)};
            m_resultp->dtypeSetBitUnsized(replicatep->width(), replicatep->dtypep()->widthMin(),
                                          replicatep->dtypep()->numeric());
        }
        void visit(AstStreamL* const streamp) override {
            m_resultp = new AstStreamL{streamp->fileline(),
                                       getFourstateExpressionValue(streamp->lhsp(), false),
                                       streamp->rhsp()->cloneTree(false)};
        }
        void visit(AstStreamR* const streamp) override {
            m_resultp = new AstStreamR{streamp->fileline(),
                                       getFourstateExpressionValue(streamp->lhsp(), false),
                                       streamp->rhsp()->cloneTree(false)};
        }
        void visit(AstCastWrap* const castWrapp) override {
            // Cast to anything to fourstate
            m_resultp = getFourstateExpressionValue(castWrapp->lhsp(), false);
        }
        void visit(AstResizeLValue* const resizep) override {
            noTmp();
            AstResizeLValue* const newp = new AstResizeLValue{
                resizep->fileline(), getFourstateExpressionValue(resizep->lhsp(), false)};
            newp->dtypeFrom(resizep);
            setTwostate(newp);
            m_resultp = newp;
        }
        void visit(AstSampled* const sampledp) override {
            AstNodeExpr* const exprp = VN_AS(sampledp->exprp(), NodeExpr);
            AstNodeExpr* const valuep = getFourstateExpressionValue(exprp, false);
            m_resultp = new AstSampled{sampledp->fileline(), valuep, valuep->dtypep(),
                                       sampledp->internal(), sampledp->assertLive()};
        }
        void visit(AstNodeVarRef* const varRefp) override {
            noTmp();
            m_fourstateVisitor.splitVar(varRefp->varp());
            AstNodeVarRef* const newp = varRefp->cloneTree(false);
            if (!newp->name().empty()) newp->name(newp->name() + FOURSTATE_VALUE_SUFFIX);
            newp->varp(getSplittedValue(varRefp->varp()));
            newp->dtypep(getSplittedValue(varRefp->varp())->dtypep());
            m_resultp = newp;
        }
        void visit(AstMemberSel* const memberp) override {
            noTmp();
            m_fourstateVisitor.splitVar(memberp->varp());
            AstMemberSel* const newp
                = new AstMemberSel{memberp->fileline(), memberp->fromp()->cloneTree(false),
                                   getSplittedValue(memberp->varp())};
            newp->access(memberp->access());
            newp->dtypep(getSplittedValue(memberp->varp())->dtypep());
            m_resultp = newp;
        }
        void visit(AstExprStmt* exprStmtp) override {
            fourstateExpressionExprStmtHandler(exprStmtp);
            m_resultp = getExprValuep(exprStmtp)->cloneTree(false);
        }
        void visit(AstNodeExpr* const exprp) override {
            exprp->v3warn(E_UNSUPPORTED,
                          "Unsupported: Operator: " << exprp->typeName() << " with --fourstate");
            // Workaround to avoid Internal errors
            m_resultp = new AstConst{exprp->fileline(), AstConst::BitFalse{}};
        }
        void visit(AstNode* const nodep) override {  // LCOV_EXCL_LINE
            nodep->v3fatalSrc("This node shall be unreachable in this visitor");
        }

        AstNodeExpr* getCache(const AstNodeExpr* const keyp) override {
            return getExprValuep(keyp);
        }
        void setCache(AstNodeExpr* keyp, AstNodeExpr* const valuep) override {
            setExprValuep(keyp, valuep);
        }

    public:
        using FourstateExpressionVisitor::FourstateExpressionVisitor;
        ~FourstateExpressionValueVisitor() override = default;

        AstNodeExpr* getFourstateExpressionValue(AstNodeExpr* const exprp,
                                                 bool putIntoTmp = true) override {
            if (!isFourstate(exprp)) {
                AstStmtExpr* const holderp
                    = new AstStmtExpr{exprp->fileline(), exprp->cloneTree(false)};
                m_fourstateVisitor.iterateChildren(holderp);
                AstNodeExpr* const resultp = holderp->exprp()->unlinkFrBack();
                holderp->deleteTree();
                return resultp;
            }
            return get(exprp, putIntoTmp);
        }
    };

    // Visitor used to get an expression with a value of an xz part of a four-state expression
    // This can be thought as a function - but a Visitor was used to be able to use vtable, create
    // some enclosing namespace and benefit from inheritance
    class FourstateExpressionXZVisitor final : public FourstateExpressionVisitor {

        void visit(AstAnd* const andp) override {
            // result.value & (a.xz | b.xz)
            FileLine* const flp = andp->fileline();
            m_resultp = new AstAnd{flp, getFourstateExpressionValue(andp),
                                   new AstOr{flp, getFourstateExpressionXZ(andp->lhsp()),
                                             getFourstateExpressionXZ(andp->rhsp())}};
        }
        void visit(AstOr* const orp) override {
            FileLine* const flp = orp->fileline();
            AstNodeExpr* const lhsXzp = getFourstateExpressionXZ(orp->lhsp());
            AstNodeExpr* const rhsXzp = getFourstateExpressionXZ(orp->rhsp());
            AstNodeExpr* const unknownResultp = new AstOr{
                flp,
                new AstOr{flp, new AstAnd{flp, lhsXzp->cloneTree(false), rhsXzp->cloneTree(false)},
                          new AstAnd{flp, lhsXzp->cloneTree(false),
                                     new AstNot{flp, getFourstateExpressionValue(orp->rhsp())}}},
                new AstAnd{flp, rhsXzp->cloneTree(false),
                           new AstNot{flp, getFourstateExpressionValue(orp->lhsp())}}};
            m_resultp = new AstCond{flp, new AstRedOr{flp, new AstOr{flp, lhsXzp, rhsXzp}},
                                    unknownResultp, createZeroOrOnesp(orp)};
        }
        void visit(AstXor* const xorp) override {
            m_resultp = new AstOr{xorp->fileline(), getFourstateExpressionXZ(xorp->lhsp()),
                                  getFourstateExpressionXZ(xorp->rhsp())};
        }
        void visit(AstNot* const notp) override {
            m_resultp = getFourstateExpressionXZ(notp->lhsp());
        }

        void visitCompare(AstNodeBiop* const cmpp) {
            // |(a.xz | b.xz)
            enforceTmp();
            FileLine* const flp = cmpp->fileline();
            m_resultp = new AstRedOr{flp, new AstOr{flp, getFourstateExpressionXZ(cmpp->lhsp()),
                                                    getFourstateExpressionXZ(cmpp->rhsp())}};
        }
        void visit(AstEq* const eqp) override {
            fourstateExpressionEqualityHandler(eqp, false);
            noTmp();
            m_resultp = getExprXZp(eqp)->cloneTree(false);
        }
        void visit(AstNeq* const neqp) override {
            fourstateExpressionEqualityHandler(neqp, true);
            noTmp();
            m_resultp = getExprXZp(neqp)->cloneTree(false);
        }
        void visit(AstGt* const gtp) override { visitCompare(gtp); }
        void visit(AstGte* const gtep) override { visitCompare(gtep); }
        void visit(AstLt* const ltp) override { visitCompare(ltp); }
        void visit(AstLte* const ltep) override { visitCompare(ltep); }
        void visit(AstGtS* const gtp) override { visitCompare(gtp); }
        void visit(AstGteS* const gtep) override { visitCompare(gtep); }
        void visit(AstLtS* const ltp) override { visitCompare(ltp); }
        void visit(AstLteS* const ltep) override { visitCompare(ltep); }

        void visit(AstEqWild* const eqWildp) override {
            fourstateExpressionWildEqualityHandler(eqWildp, false);
            noTmp();
            m_resultp = getExprXZp(eqWildp)->cloneTree(false);
        }
        void visit(AstNeqWild* const neqWildp) override {
            fourstateExpressionWildEqualityHandler(neqWildp, true);
            noTmp();
            m_resultp = getExprXZp(neqWildp)->cloneTree(false);
        }
        void visit(AstShiftL* const shiftlp) override {
            // |b.xz ? '1 : (a.xz << b.value)
            FileLine* const flp = shiftlp->fileline();
            m_resultp
                = new AstCond{flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftlp->rhsp())},
                              createZeroOrOnesp(shiftlp->lhsp(), true),
                              new AstShiftL{flp, getFourstateExpressionXZ(shiftlp->lhsp(), false),
                                            getFourstateExpressionValue(shiftlp->rhsp())}};
        }
        void visit(AstShiftR* const shiftrp) override {
            // |b.xz ? '1 : (a.xz >> b.value)
            FileLine* const flp = shiftrp->fileline();
            m_resultp
                = new AstCond{flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftrp->rhsp())},
                              createZeroOrOnesp(shiftrp->lhsp(), true),
                              new AstShiftR{flp, getFourstateExpressionXZ(shiftrp->lhsp(), false),
                                            getFourstateExpressionValue(shiftrp->rhsp())}};
        }
        void visit(AstShiftRS* const shiftrsp) override {
            // |b.xz ? '1 : (a.xz >>> b.value)
            FileLine* const flp = shiftrsp->fileline();
            m_resultp = new AstCond{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(shiftrsp->rhsp())},
                createZeroOrOnesp(shiftrsp->lhsp(), true),
                new AstShiftRS{flp, getFourstateExpressionXZ(shiftrsp->lhsp(), false),
                               getFourstateExpressionValue(shiftrsp->rhsp()), shiftrsp->width()}};
        }
        void visit(AstExtend* const extendp) override {
            FileLine* const flp = extendp->fileline();
            m_resultp = new AstExtend{flp, getFourstateExpressionXZ(extendp->lhsp(), false),
                                      extendp->width()};
        }
        void visit(AstExtendS* const extendsp) override {
            FileLine* const flp = extendsp->fileline();
            m_resultp = new AstExtendS{flp, getFourstateExpressionXZ(extendsp->lhsp(), false),
                                       extendsp->width()};
        }
        void visit(AstCReset* const cresetp) override {  // LCOV_EXCL_LINE
            cresetp->v3fatalSrc("This shall never be reached - CReset shall never be under "
                                "anything but AstNodeAssign");
        }
        void visit(AstConst* const constp) override {
            noTmp();
            AstConst* const newp = constp->cloneTree(false);
            newp->num().opBitsXZ(constp->num());
            newp->dtypeSetBitSized(newp->width(), newp->dtypep()->numeric());
            m_resultp = newp;
        }
        void visit(AstRedAnd* const redAndp) override {
            // &(a.value | a.xz) & |a.xz
            FileLine* const flp = redAndp->fileline();
            m_resultp = new AstAnd{flp, getFourstateExpressionValue(redAndp),
                                   new AstRedOr{flp, getFourstateExpressionXZ(redAndp->lhsp())}};
        }
        void visit(AstRedOr* const redOrp) override {
            // |a.xz & ~|(a.value & ~a.xz)
            FileLine* const flp = redOrp->fileline();
            m_resultp = new AstAnd{
                flp, new AstRedOr{flp, getFourstateExpressionXZ(redOrp->lhsp())},
                new AstNot{
                    flp,
                    new AstRedOr{flp, new AstAnd{flp, getFourstateExpressionValue(redOrp->lhsp()),
                                                 new AstNot{flp, getFourstateExpressionXZ(
                                                                     redOrp->lhsp())}}}}};
        }
        void visit(AstRedXor* const redXorp) override {
            // |a.xz
            m_resultp
                = new AstRedOr{redXorp->fileline(), getFourstateExpressionXZ(redXorp->lhsp())};
        }

        void visit(AstNegate* const negatep) override {
            // Unary arithmetic propagates any X/Z bit to every result bit.
            FileLine* const flp = negatep->fileline();
            m_resultp
                = new AstCond{flp, new AstRedOr{flp, getFourstateExpressionXZ(negatep->lhsp())},
                              createZeroOrOnesp(negatep, true), createZeroOrOnesp(negatep)};
        }

        void getFourstateExpressionArithmeticXZ(AstNodeBiop* const biop) {
            // |a.xz || |b.xz ? '1 : '0.  The operands need not have the same width.
            FileLine* const flp = biop->fileline();
            m_resultp = new AstCond{
                flp,
                new AstLogOr{flp, new AstRedOr{flp, getFourstateExpressionXZ(biop->lhsp())},
                             new AstRedOr{flp, getFourstateExpressionXZ(biop->rhsp())}},
                createZeroOrOnesp(biop, true), createZeroOrOnesp(biop)};
        }
        void visit(AstAdd* const addp) override { getFourstateExpressionArithmeticXZ(addp); }
        void visit(AstSub* const subp) override { getFourstateExpressionArithmeticXZ(subp); }
        void visit(AstMul* const mulp) override { getFourstateExpressionArithmeticXZ(mulp); }
        void visit(AstMulS* const mulsp) override { getFourstateExpressionArithmeticXZ(mulsp); }
        void visit(AstPow* const powp) override { getFourstateExpressionArithmeticXZ(powp); }
        void visit(AstPowSS* const powssp) override { getFourstateExpressionArithmeticXZ(powssp); }
        void visit(AstPowSU* const powsup) override { getFourstateExpressionArithmeticXZ(powsup); }
        void visit(AstPowUS* const powusp) override { getFourstateExpressionArithmeticXZ(powusp); }

        void getFourstateExpressionDivValue(AstNodeBiop* const biop) {
            // |(a.xz | b.xz) | ~|b.value ? '1 : '0
            FileLine* const flp = biop->fileline();
            m_resultp = new AstCond{
                flp,
                new AstOr{
                    flp,
                    new AstRedOr{flp, new AstOr{flp, getFourstateExpressionXZ(biop->lhsp()),
                                                getFourstateExpressionXZ(biop->rhsp())}},
                    new AstNot{flp, new AstRedOr{flp, getFourstateExpressionValue(biop->rhsp())}}},
                createZeroOrOnesp(biop, true), createZeroOrOnesp(biop, false)};
        }
        void visit(AstDiv* const divp) override { getFourstateExpressionDivValue(divp); }
        void visit(AstDivS* const divsp) override { getFourstateExpressionDivValue(divsp); }
        void visit(AstModDiv* const moddivp) override { getFourstateExpressionDivValue(moddivp); }
        void visit(AstModDivS* const moddivsp) override {
            getFourstateExpressionDivValue(moddivsp);
        }

        void visit(AstConcat* const concatp) override {
            // {a.xz, b.xz}
            m_resultp = new AstConcat{concatp->fileline(),
                                      getFourstateExpressionXZ(concatp->lhsp(), false),
                                      getFourstateExpressionXZ(concatp->rhsp(), false)};
        }
        void visit(AstReplicate* const replicatep) override {
            // {count{src.value}}
            // IEEE 1800-2023 11.4.12.1 Replication operator:
            // 'A replication operator (also called a multiple concatenation) is expressed by a
            // concatenation preceded by a non-negative, non-x, and non-z constant expression,
            // called a multiplier'...
            // Because of that `replicatep->countp()` is just cloned
            m_resultp = new AstReplicate{replicatep->fileline(),
                                         getFourstateExpressionXZ(replicatep->srcp(), false),
                                         replicatep->countp()->cloneTree(false)};
            m_resultp->dtypeSetBitUnsized(replicatep->width(), replicatep->dtypep()->widthMin(),
                                          replicatep->dtypep()->numeric());
        }
        void visit(AstStreamL* const streamp) override {
            m_resultp = new AstStreamL{streamp->fileline(),
                                       getFourstateExpressionXZ(streamp->lhsp(), false),
                                       streamp->rhsp()->cloneTree(false)};
        }
        void visit(AstStreamR* const streamp) override {
            m_resultp = new AstStreamR{streamp->fileline(),
                                       getFourstateExpressionXZ(streamp->lhsp(), false),
                                       streamp->rhsp()->cloneTree(false)};
        }
        void visit(AstCastWrap* const castWrapp) override {
            // Cast to anything to fourstate
            m_resultp = getFourstateExpressionXZ(castWrapp->lhsp(), false);
        }
        void visit(AstSampled* const sampledp) override {
            AstNodeExpr* const exprp = VN_AS(sampledp->exprp(), NodeExpr);
            AstNodeExpr* const xzp = getFourstateExpressionXZ(exprp, false);
            m_resultp = new AstSampled{sampledp->fileline(), xzp, xzp->dtypep(),
                                       sampledp->internal(), sampledp->assertLive()};
        }
        void visit(AstNodeFTaskRef* const funcp) override {
            fourstateExpressionFuncRefHandler(funcp);
            noTmp();
            m_resultp = getExprXZp(funcp)->cloneTree(false);
        }
        void visit(AstCond* const condp) override {
            fourstateExpressionCondHandler(condp);
            noTmp();
            m_resultp = getExprXZp(condp)->cloneTree(false);
        }
        void visit(AstLogAnd* const logAndp) override {
            fourstateExpressionLogAndHandler(logAndp);
            noTmp();
            m_resultp = getExprXZp(logAndp)->cloneTree(false);
        }
        void visit(AstLogOr* const logOrp) override {
            fourstateExpressionLogOrHandler(logOrp);
            noTmp();
            m_resultp = getExprXZp(logOrp)->cloneTree(false);
        }
        void visit(AstLogNot* const logNotp) override {
            fourstateExpressionLogNotHandler(logNotp);
            noTmp();
            m_resultp = getExprXZp(logNotp)->cloneTree(false);
        }
        void visit(AstSel* const selp) override {
            m_resultp = m_fourstateVisitor.getFourstateExpressionSelHandler(
                selp, getFourstateExpressionXZ(selp->fromp(), false), false);
        }
        void visit(AstResizeLValue* const resizep) override {
            noTmp();
            AstResizeLValue* const newp = new AstResizeLValue{
                resizep->fileline(), getFourstateExpressionXZ(resizep->lhsp(), false)};
            newp->dtypeFrom(resizep);
            setTwostate(newp);
            m_resultp = newp;
        }
        void visit(AstArraySel* const selp) override {
            if (!isFourstate(selp->fromp())) {
                // A select from a two-state array has no X/Z plane. In particular, do not build
                // an AstArraySel over the scalar all-zero placeholder returned for the array's
                // absent X/Z plane.
                noTmp();
                m_resultp = createZeroOrOnesp(selp);
                return;
            }
            m_resultp = m_fourstateVisitor.getFourstateExpressionArraySelHandler(
                selp, getFourstateExpressionXZ(selp->fromp(), false));
        }
        void visit(AstSliceSel* const selp) override {
            noTmp();
            AstSliceSel* const newp
                = new AstSliceSel{selp->fileline(), getFourstateExpressionXZ(selp->fromp(), false),
                                  selp->declRange()};
            newp->dtypeFrom(selp);
            setTwostate(newp);
            m_resultp = newp;
        }
        void visit(AstAssocSel* const selp) override {
            m_resultp = m_fourstateVisitor.getFourstateExpressionAssocSelHandler(selp, true);
        }
        void visit(AstCMethodHard* const methodp) override {
            noTmp();
            m_resultp
                = m_fourstateVisitor.newFourstateContainerMethodExpressionPlane(methodp, true);
        }
        void visit(AstLambdaArgRef* const nodep) override {
            noTmp();
            m_resultp = m_fourstateVisitor.newFourstateFilterLambdaPlane(nodep, true);
        }
        void visit(AstInitArray* const initp) override {
            noTmp();
            m_resultp = fourstateExpressionInitArray(initp, true);
        }
        void visit(AstConsAssoc* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsAssoc(consp, true);
        }
        void visit(AstConsDynArray* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsDynArray(consp, true);
        }
        void visit(AstConsQueue* const consp) override {
            noTmp();
            m_resultp = fourstateExpressionConsQueue(consp, true);
        }
        void visit(AstSetAssoc* const setp) override {
            noTmp();
            m_resultp = fourstateExpressionSetAssoc(setp, true);
        }
        void visit(AstNodeVarRef* const varRefp) override {
            noTmp();
            m_fourstateVisitor.splitVar(varRefp->varp());
            AstNodeVarRef* const newp = varRefp->cloneTree(false);
            if (!newp->name().empty()) newp->name(newp->name() + FOURSTATE_XZ_SUFFIX);
            newp->varp(getSplittedXZ(varRefp->varp()));
            newp->dtypep(getSplittedXZ(varRefp->varp())->dtypep());
            m_resultp = newp;
        }
        void visit(AstMemberSel* const memberp) override {
            noTmp();
            m_fourstateVisitor.splitVar(memberp->varp());
            AstMemberSel* const newp
                = new AstMemberSel{memberp->fileline(), memberp->fromp()->cloneTree(false),
                                   getSplittedXZ(memberp->varp())};
            newp->access(memberp->access());
            newp->dtypep(getSplittedXZ(memberp->varp())->dtypep());
            m_resultp = newp;
        }
        void visit(AstExprStmt* exprStmtp) override {
            fourstateExpressionExprStmtHandler(exprStmtp);
            m_resultp = getExprXZp(exprStmtp)->cloneTree(false);
        }
        void visit(AstNodeExpr* const exprp) override {
            exprp->v3warn(E_UNSUPPORTED,
                          "Unsupported: Operator: " << exprp->typeName() << " with --fourstate");
            // Workaround to avoid Internal errors
            m_resultp = new AstConst{exprp->fileline(), AstConst::BitFalse{}};
        }
        void visit(AstNode* const nodep) override {  // LCOV_EXCL_LINE
            nodep->v3fatalSrc("This node shall be unreachable in this visitor");
        }

        AstNodeExpr* getCache(const AstNodeExpr* const keyp) override { return getExprXZp(keyp); }
        void setCache(AstNodeExpr* keyp, AstNodeExpr* const valuep) override {
            setExprXZp(keyp, valuep);
        }

    public:
        using FourstateExpressionVisitor::FourstateExpressionVisitor;
        ~FourstateExpressionXZVisitor() override = default;

        AstNodeExpr* getFourstateExpressionXZ(AstNodeExpr* const exprp,
                                              bool putIntoTmp = true) override {
            if (!isFourstate(exprp)) return createZeroOrOnesp(exprp);
            return get(exprp, putIntoTmp);
        }
    };

    FourstateExpressionValueVisitor
        m_fourstateGeneratorValueVisitor;  // Generator of four-state expressions (value part)
    FourstateExpressionXZVisitor
        m_fourstateGeneratorXZVisitor;  // Generator of four-state expressions (xz part)

    AstNodeExpr* getFourstateExpressionValue(AstNodeExpr* const exprp, bool putIntoTmp = false) {
        if (AstCReset* const cresetp = VN_CAST(exprp, CReset)) {
            // This is here instead in the visitor because CReset shall never be nested into
            // the expression and also it is a very special case
            return cresetp->cloneTree(false);
        }
        AstNodeExpr* const result
            = m_fourstateGeneratorValueVisitor.getFourstateExpressionValue(exprp, putIntoTmp);
        FourstateLogicTypePropagator{result};
        return result;
    }
    AstNodeExpr* getFourstateExpressionXZ(AstNodeExpr* const exprp, bool putIntoTmp = false) {
        if (AstCReset* const cresetp = VN_CAST(exprp, CReset)) {
            // This is here instead in the visitor because CReset shall never be nested into
            // the expression and also it is a very special case
            return cresetp->cloneTree(false);
        }
        AstNodeExpr* const result
            = m_fourstateGeneratorXZVisitor.getFourstateExpressionXZ(exprp, putIntoTmp);
        FourstateLogicTypePropagator{result};
        return result;
    }
    AstNodeExpr* getTruthExpr(AstNodeExpr* const exprp) {
        UASSERT_OBJ(isFourstate(exprp), exprp,
                    "This function is ment to be called on four-state expressions");
        // a.value && !a.xz
        FileLine* const flp = exprp->fileline();
        AstLogAnd* const result
            = new AstLogAnd{flp, getFourstateExpressionValue(exprp),
                            new AstLogNot{flp, getFourstateExpressionXZ(exprp)}};
        setFourstate(result, false);
        setFourstate(result->rhsp(), false);
        return result;
    }
    AstNodeExpr* getTwoStateCast(AstNodeExpr* const exprp) {
        UASSERT_OBJ(isFourstate(exprp), exprp,
                    "This function is ment to be called on four-state expressions");
        // (a.value & (~a.xz))
        FileLine* const flp = exprp->fileline();
        AstAnd* const result = new AstAnd{flp, getFourstateExpressionValue(exprp),
                                          new AstNot{flp, getFourstateExpressionXZ(exprp)}};
        setFourstate(result, false);
        setFourstate(result->rhsp(), false);
        return result;
    }

    AstNodeExpr* getCaseEquality(AstNodeExpr* const lhsp, AstNodeExpr* const rhsp) {
        FileLine* const flp = lhsp->fileline();
        const auto andReducer = [flp](AstNodeExpr* const ap, AstNodeExpr* const bp) {
            return new AstLogAnd{flp, ap, bp};
        };
        if (isFourstate(lhsp) && isFourstate(rhsp)) {
            AstNodeExpr* const lhsValuep = getFourstateExpressionValue(lhsp);
            AstNodeExpr* const rhsValuep = getFourstateExpressionValue(rhsp);
            AstNodeExpr* const lhsXzp = getFourstateExpressionXZ(lhsp);
            AstNodeExpr* const rhsXzp = getFourstateExpressionXZ(rhsp);
            AstNodeExpr* const resultp = buildFixedUnpackedQuad(
                lhsValuep, rhsValuep, lhsXzp, rhsXzp,
                [](const AstNodeExpr* const lhsValueLeafp, const AstNodeExpr* const rhsValueLeafp,
                   const AstNodeExpr* const lhsXZLeafp, const AstNodeExpr* const rhsXZLeafp) {
                    FileLine* const leafFlp = lhsValueLeafp->fileline();
                    return new AstLogAnd{leafFlp,
                                         new AstEq{leafFlp,
                                                   const_cast<AstNodeExpr*>(lhsValueLeafp),
                                                   const_cast<AstNodeExpr*>(rhsValueLeafp)},
                                         new AstEq{leafFlp, const_cast<AstNodeExpr*>(lhsXZLeafp),
                                                   const_cast<AstNodeExpr*>(rhsXZLeafp)}};
                },
                andReducer);
            if (VN_IS(lhsValuep->dtypep()->skipRefp(), UnpackArrayDType)) {
                pushDeletep(lhsValuep);
                pushDeletep(rhsValuep);
                pushDeletep(lhsXzp);
                pushDeletep(rhsXzp);
            }
            return resultp;
        }
        if (isFourstate(lhsp) || isFourstate(rhsp)) {
            AstNodeExpr* const fourstatep = isFourstate(lhsp) ? lhsp : rhsp;
            AstNodeExpr* const twostatep = isFourstate(lhsp) ? rhsp : lhsp;
            AstNodeExpr* const valuep = getFourstateExpressionValue(fourstatep);
            AstNodeExpr* const xzp = getFourstateExpressionXZ(fourstatep);
            AstNodeExpr* const twoValuep = twostatep->cloneTree(false);
            AstNodeExpr* const resultp = buildFixedUnpackedTriple(
                valuep, twoValuep, xzp,
                [](const AstNodeExpr* const valueLeafp, const AstNodeExpr* const twoValueLeafp,
                   const AstNodeExpr* const xzLeafp) {
                    FileLine* const leafFlp = valueLeafp->fileline();
                    return new AstLogAnd{
                        leafFlp,
                        new AstLogNot{leafFlp,
                                      new AstRedOr{leafFlp, const_cast<AstNodeExpr*>(xzLeafp)}},
                        new AstEq{leafFlp, const_cast<AstNodeExpr*>(valueLeafp),
                                  const_cast<AstNodeExpr*>(twoValueLeafp)}};
                },
                andReducer);
            if (VN_IS(valuep->dtypep()->skipRefp(), UnpackArrayDType)) {
                pushDeletep(valuep);
                pushDeletep(xzp);
                pushDeletep(twoValuep);
            }
            return resultp;
        }
        return new AstEq{flp, lhsp->cloneTree(false), rhsp->cloneTree(false)};
    }

    AstNodeExpr* getWildcardCaseEquality(AstNodeExpr* const lhsp, AstNodeExpr* const rhsp,
                                         const bool casex) {
        FileLine* const flp = lhsp->fileline();
        AstNodeExpr* const lhsValuep = getFourstateExpressionValue(lhsp);
        AstNodeExpr* const rhsValuep = getFourstateExpressionValue(rhsp);
        AstNodeExpr* const lhsXzp = getFourstateExpressionXZ(lhsp);
        AstNodeExpr* const rhsXzp = getFourstateExpressionXZ(rhsp);
        AstNodeExpr* wildcardp;
        if (casex) {
            wildcardp = new AstOr{flp, lhsXzp->cloneTree(false), rhsXzp->cloneTree(false)};
        } else {
            // In casez, only Z/? is a wildcard.  In the canonical A/B encoding Z=01 and X=11.
            wildcardp = new AstOr{flp,
                                  new AstAnd{flp, lhsXzp->cloneTree(false),
                                             new AstNot{flp, lhsValuep->cloneTree(false)}},
                                  new AstAnd{flp, rhsXzp->cloneTree(false),
                                             new AstNot{flp, rhsValuep->cloneTree(false)}}};
        }
        AstNodeExpr* differencep = new AstXor{flp, lhsValuep, rhsValuep};
        if (!casex) {
            differencep = new AstOr{flp, differencep, new AstXor{flp, lhsXzp, rhsXzp}};
        } else {
            pushDeletep(lhsXzp);
            pushDeletep(rhsXzp);
        }
        return new AstLogNot{
            flp, new AstRedOr{flp, new AstAnd{flp, differencep, new AstNot{flp, wildcardp}}}};
    }

    AstNodeExpr* getInsideMatch(AstNodeExpr* const selectorp, AstNodeExpr* const itemp) {
        FileLine* const flp = selectorp->fileline();
        if (AstInsideRange* const rangep = VN_CAST(itemp, InsideRange)) {
            AstNodeExpr* const rangetestp = rangep->newAndFromInside(
                selectorp->cloneTree(false), rangep->lhsp()->cloneTree(false),
                rangep->rhsp()->cloneTree(false));
            FourstateLogicTypePropagator{rangetestp};
            if (!isFourstate(rangetestp)) return rangetestp;
            AstNodeExpr* const resultp = getTruthExpr(rangetestp);
            pushDeletep(rangetestp);
            return resultp;
        }
        AstEqWild* const equalp
            = new AstEqWild{flp, selectorp->cloneTree(false), itemp->cloneTree(false)};
        FourstateLogicTypePropagator{equalp};
        if (!isFourstate(equalp)) return equalp;
        AstNodeExpr* const resultp = getTruthExpr(equalp);
        pushDeletep(equalp);
        return resultp;
    }

    static AstVar* simpleFourstateLvalueVarp(AstNodeExpr* exprp) {
        while (true) {
            if (AstSel* const selp = VN_CAST(exprp, Sel)) {
                const AstConst* const lsbp = VN_CAST(selp->lsbp(), Const);
                if (!lsbp || lsbp->num().isAnyXZ() || selp->width() > selp->fromp()->width()) {
                    return nullptr;
                }
                V3Number maxLsb{selp->fileline(), 32,
                                static_cast<uint32_t>(selp->fromp()->width() - selp->width())};
                if (!V3Unknown::isStaticlyGte(maxLsb, lsbp)) return nullptr;
                exprp = selp->fromp();
                continue;
            }
            if (AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
                const AstConst* const indexp = VN_CAST(selp->bitp(), Const);
                const AstNodeArrayDType* const dtypep
                    = VN_AS(selp->fromp()->dtypep()->skipRefp(), NodeArrayDType);
                if (!indexp || indexp->num().isAnyXZ() || indexp->toSInt() < 0
                    || indexp->toSInt() >= dtypep->elementsConst()) {
                    return nullptr;
                }
                exprp = selp->fromp();
                continue;
            }
            if (AstSliceSel* const selp = VN_CAST(exprp, SliceSel)) {
                exprp = selp->fromp();
                continue;
            }
            if (AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
                if (isFourstate(selp->bitp())) return nullptr;
                exprp = selp->fromp();
                continue;
            }
            if (AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
                if (methodp->method() != VCMethod::ARRAY_AT_WRITE
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK) {
                    return nullptr;
                }
                if (methodp->pinsp() && isFourstate(methodp->pinsp())) return nullptr;
                exprp = methodp->fromp();
                continue;
            }
            break;
        }
        if (AstNodeVarRef* const refp = VN_CAST(exprp, NodeVarRef)) return refp->varp();
        if (AstMemberSel* const memberp = VN_CAST(exprp, MemberSel)) return memberp->varp();
        return nullptr;
    }

    // Return the outermost member whose receiver identifies a runtime-selected target.
    static AstMemberSel* dynamicMemberLvaluep(AstNodeExpr* exprp) {
        while (exprp) {
            if (AstSel* const selp = VN_CAST(exprp, Sel)) {
                exprp = selp->fromp();
            } else if (AstNodeSel* const selp = VN_CAST(exprp, NodeSel)) {
                exprp = selp->fromp();
            } else if (AstStructSel* const selp = VN_CAST(exprp, StructSel)) {
                exprp = selp->fromp();
            } else if (AstResizeLValue* const resizep = VN_CAST(exprp, ResizeLValue)) {
                exprp = resizep->lhsp();
            } else if (AstExprStmt* const stmtp = VN_CAST(exprp, ExprStmt)) {
                exprp = stmtp->resultp();
            } else if (AstCond* const condp = VN_CAST(exprp, Cond)) {
                if (AstMemberSel* const memberp = dynamicMemberLvaluep(condp->thenp())) {
                    return memberp;
                }
                exprp = condp->elsep();
            } else if (AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
                if (methodp->method() != VCMethod::ARRAY_AT_WRITE
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK) {
                    return nullptr;
                }
                exprp = methodp->fromp();
            } else if (AstMemberSel* const memberp = VN_CAST(exprp, MemberSel)) {
                if (memberp->fromp()->isClassHandleValue()) return memberp;
                if (const AstIfaceRefDType* const ifacep
                    = VN_CAST(memberp->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
                    if (ifacep->isVirtual()) return memberp;
                }
                exprp = memberp->fromp();
            } else {
                return nullptr;
            }
        }
        return nullptr;
    }

    static bool simpleFourstatePinLvalue(AstNodeExpr* const exprp) {
        if (const AstConcat* const concatp = VN_CAST(exprp, Concat)) {
            return simpleFourstatePinLvalue(concatp->lhsp())
                   && simpleFourstatePinLvalue(concatp->rhsp());
        }
        return simpleFourstateLvalueVarp(exprp);
    }

    static void markOutputLvalueSels(AstNodeExpr* exprp) {
        // Width processing may wrap an output actual in ResizeLValue and Extend/ExtendS.  Follow
        // only that lvalue spine; selections in index expressions remain ordinary reads.
        while (exprp) {
            if (AstResizeLValue* const resizep = VN_CAST(exprp, ResizeLValue)) {
                exprp = resizep->lhsp();
            } else if (AstExtend* const extendp = VN_CAST(exprp, Extend)) {
                exprp = extendp->lhsp();
            } else if (AstExtendS* const extendp = VN_CAST(exprp, ExtendS)) {
                exprp = extendp->lhsp();
            } else if (AstSel* const selp = VN_CAST(exprp, Sel)) {
                setSelpHandled(selp);
                exprp = selp->fromp();
            } else {
                break;
            }
        }
    }

    AstNodeExpr* newFourstateToString(AstNodeExpr* const exprp) {
        FileLine* const flp = exprp->fileline();
        if (const AstUnpackArrayDType* const arrayp
            = VN_CAST(exprp->dtypep()->skipRefp(), UnpackArrayDType)) {
            // Match VlUnpacked::to_string(), but format each element while its X/Z plane is still
            // available. AstToStringN cannot carry the parallel plane through to the runtime.
            AstNodeExpr* resultp = new AstConst{flp, AstConst::String{}, "'{"};
            for (int i = 0; i < arrayp->elementsConst(); ++i) {
                if (i != 0) {
                    resultp = new AstConcatN{flp, resultp,
                                             new AstConst{flp, AstConst::String{}, ", "}};
                }
                AstArraySel* const elementp = new AstArraySel{flp, exprp->cloneTree(false), i};
                FourstateLogicTypePropagator{elementp};
                resultp = new AstConcatN{flp, resultp, newFourstateToString(elementp)};
            }
            resultp = new AstConcatN{flp, resultp, new AstConst{flp, AstConst::String{}, "}"}};
            pushDeletep(exprp);
            return resultp;
        }
        const AstNodeDType* elementDTypep = exprp->dtypep()->skipRefp();
        while (true) {
            if (const AstQueueDType* const queuep = VN_CAST(elementDTypep, QueueDType)) {
                elementDTypep = queuep->subDTypep()->skipRefp();
            } else if (const AstDynArrayDType* const arrayp
                       = VN_CAST(elementDTypep, DynArrayDType)) {
                elementDTypep = arrayp->subDTypep()->skipRefp();
            } else {
                break;
            }
        }
        if (VN_IS(exprp->dtypep()->skipRefp(), QueueDType)
            || VN_IS(exprp->dtypep()->skipRefp(), DynArrayDType)) {
            AstCExpr* const resultp = new AstCExpr{flp, AstCExpr::Pure{}};
            resultp->add("VL_TO_STRING_FOURSTATE(");
            resultp->add(getFourstateExpressionValue(exprp, false));
            resultp->add(", ");
            resultp->add(getFourstateExpressionXZ(exprp, false));
            resultp->add(", " + cvtToStr(elementDTypep->width()) + ")");
            resultp->dtypeSetString();
            pushDeletep(exprp);
            return resultp;
        }
        // Integral values use the same assignment-pattern spelling as VL_TO_STRING. The normal
        // SFormat visitor below packs the value and X/Z planes and selects the four-state format
        // attribute, so mixed X/Z digits are preserved rather than cast to two-state.
        return new AstSFormatF{flp, "'h%0x", false, exprp};
    }

    static const AstNodeVarRef* simpleFourstateLvalueRefp(const AstNodeExpr* exprp) {
        while (true) {
            if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
                exprp = selp->fromp();
                continue;
            }
            if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
                exprp = selp->fromp();
                continue;
            }
            if (const AstMemberSel* const memberp = VN_CAST(exprp, MemberSel)) {
                exprp = memberp->fromp();
                continue;
            }
            break;
        }
        return VN_CAST(exprp, NodeVarRef);
    }

    AssignWTarget assignWTarget(const AstNodeExpr* const lhsp, const AstVar* const varp) const {
        AssignWTarget target;
        target.modp = m_modp;
        target.varp = varp;
        const AstNodeVarRef* const rootRefp = simpleFourstateLvalueRefp(lhsp);
        target.rootVarp = rootRefp ? rootRefp->varp() : varp;
        if (const AstVarXRef* const xrefp = VN_CAST(rootRefp, VarXRef)) {
            target.hierarchical = true;
            target.dotted = xrefp->dotted();
            target.inlinedDots = xrefp->inlinedDots();
        }
        const AstNodeExpr* exprp = lhsp;
        while (exprp) {
            if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
                const AstConst* const indexp = VN_AS(selp->lsbp(), Const);
                target.selections.push_back({AssignWTarget::Selection::Kind::PACKED,
                                             indexp->toSInt(),
                                             static_cast<uint32_t>(selp->width())});
                exprp = selp->fromp();
                continue;
            }
            if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
                const AstConst* const indexp = VN_AS(selp->bitp(), Const);
                target.selections.push_back(
                    {AssignWTarget::Selection::Kind::UNPACKED, indexp->toSInt(), 1});
                exprp = selp->fromp();
                continue;
            }
            if (const AstMemberSel* const memberp = VN_CAST(exprp, MemberSel)) {
                exprp = memberp->fromp();
                continue;
            }
            break;
        }
        return target;
    }

    AstSel* newDynamicLvaluePlaneSel(AstSel* const selp, AstNodeExpr* const lsbp,
                                     const bool xzPlane) {
        AstSel* const newp = selp->cloneTree(false);
        pushDeletep(newp->fromp()->unlinkFrBack());
        pushDeletep(newp->lsbp()->unlinkFrBack());
        // Keep the selected plane as an lvalue. In particular, an unpacked array element must
        // not be captured into the read temporary normally requested for expression results.
        newp->fromp(xzPlane ? getFourstateExpressionXZ(selp->fromp(), false)
                            : getFourstateExpressionValue(selp->fromp(), false));
        newp->lsbp(lsbp);
        setSelpHandled(newp);
        return newp;
    }

    AstArraySel* newDynamicLvaluePlaneArraySel(AstArraySel* const selp, AstNodeExpr* const indexp,
                                               const bool xzPlane) {
        AstArraySel* const newp = selp->cloneTree(false);
        pushDeletep(newp->fromp()->unlinkFrBack());
        pushDeletep(newp->bitp()->unlinkFrBack());
        newp->fromp(xzPlane ? getFourstateExpressionXZ(selp->fromp(), false)
                            : getFourstateExpressionValue(selp->fromp(), false));
        newp->bitp(indexp);
        // AstArraySel also represents selections from queues, dynamic arrays, and nested array
        // expressions.  The selected plane has the two-state equivalent of the original element
        // type; deriving it through AstNodeArrayDType would reject those other containers and can
        // also see an already-selected basic dtype in a nested chain.
        newp->dtypep(twoStatePlaneDType(selp->dtypep()));
        return newp;
    }

    // Recreate a selection chain ending in 'selp' in one of the two-state planes.  An unpacked
    // array of packed structs is represented as Sel(ArraySel(...)) after width processing (or as
    // MemberSel(ArraySel(...)) before it), so converting just the ArraySel would leave the outer
    // selection attached to the original four-state array.
    AstNodeExpr* newDynamicLvaluePlaneSelection(AstNodeExpr* const exprp, AstArraySel* const selp,
                                                AstNodeExpr* const indexp, const bool xzPlane,
                                                AstNodeExpr* const packedLsbp = nullptr) {
        if (exprp == selp) return newDynamicLvaluePlaneArraySel(selp, indexp, xzPlane);

        if (AstSel* const outerSelp = VN_CAST(exprp, Sel)) {
            AstSel* const newp = outerSelp->cloneTree(false);
            pushDeletep(newp->fromp()->unlinkFrBack());
            newp->fromp(newDynamicLvaluePlaneSelection(outerSelp->fromp(), selp, indexp, xzPlane,
                                                       packedLsbp));
            if (packedLsbp) {
                pushDeletep(newp->lsbp()->unlinkFrBack());
                newp->lsbp(packedLsbp->cloneTree(false));
            }
            newp->dtypep(twoStatePlaneDType(outerSelp->dtypep()));
            setSelpHandled(newp);
            return newp;
        }

        AstMemberSel* const memberp = VN_AS(exprp, MemberSel);
        splitVar(memberp->varp());
        AstMemberSel* const newp = new AstMemberSel{
            memberp->fileline(),
            newDynamicLvaluePlaneSelection(memberp->fromp(), selp, indexp, xzPlane, packedLsbp),
            xzPlane ? getSplittedXZ(memberp->varp()) : getSplittedValue(memberp->varp())};
        newp->access(memberp->access());
        newp->dtypep(xzPlane ? getSplittedXZ(memberp->varp())->dtypep()
                             : getSplittedValue(memberp->varp())->dtypep());
        return newp;
    }

    static void liftPackedAssignWDriver(AstAssignW* const valueAssignp,
                                        AstAssignW* const xzAssignp) {
        AstNodeExpr* selectedp = valueAssignp->lhsp();
        uint32_t lsb = 0;
        while (AstSel* const selp = VN_CAST(selectedp, Sel)) {
            lsb += VN_AS(selp->lsbp(), Const)->toUInt();
            selectedp = selp->fromp();
        }
        if (selectedp == valueAssignp->lhsp()) return;

        FileLine* const flp = valueAssignp->fileline();
        const uint32_t baseWidth = static_cast<uint32_t>(selectedp->width());
        const uint32_t selectWidth = static_cast<uint32_t>(valueAssignp->lhsp()->width());
        UASSERT_OBJ(lsb + selectWidth <= baseWidth, valueAssignp,
                    "Packed continuous-assignment selection exceeds its base");
        valueAssignp->fourstateNetDriverLsb(lsb);
        valueAssignp->fourstateNetDriverWidth(selectWidth);
        xzAssignp->fourstateNetDriverLsb(lsb);
        xzAssignp->fourstateNetDriverWidth(selectWidth);

        const auto liftRhs = [flp, baseWidth, lsb](AstNodeExpr* const rhsp) {
            AstExtend* const extendedp = new AstExtend{flp, rhsp, static_cast<int>(baseWidth)};
            return lsb == 0
                       ? static_cast<AstNodeExpr*>(extendedp)
                       : static_cast<AstNodeExpr*>(new AstShiftL{
                             flp, extendedp, new AstConst{flp, lsb}, static_cast<int>(baseWidth)});
        };

        AstNodeExpr* const valueBasep = selectedp->cloneTree(false);
        AstNodeExpr* xzSelectedp = xzAssignp->lhsp();
        while (AstSel* const selp = VN_CAST(xzSelectedp, Sel)) { xzSelectedp = selp->fromp(); }
        AstNodeExpr* const xzBasep = xzSelectedp->cloneTree(false);

        AstNodeExpr* const valueRhsp = valueAssignp->rhsp()->unlinkFrBack();
        AstNodeExpr* const xzRhsp = xzAssignp->rhsp()->unlinkFrBack();
        valueAssignp->lhsp()->unlinkFrBack()->deleteTree();
        xzAssignp->lhsp()->unlinkFrBack()->deleteTree();
        valueAssignp->lhsp(valueBasep);
        xzAssignp->lhsp(xzBasep);
        valueAssignp->rhsp(liftRhs(valueRhsp));

        AstConst* const undrivenp
            = new AstConst{flp, AstConst::WidthedValue{}, static_cast<int>(baseWidth), 0};
        undrivenp->num().setAllBits1();
        for (uint32_t bit = lsb; bit < lsb + selectWidth; ++bit) {
            undrivenp->num().setBit(static_cast<int>(bit), 0);
        }
        undrivenp->dtypeSetBitSized(static_cast<int>(baseWidth), VSigning::UNSIGNED);
        xzAssignp->rhsp(new AstOr{flp, undrivenp, liftRhs(xzRhsp)});
        valueAssignp->dtypeFrom(valueBasep);
        xzAssignp->dtypeFrom(xzBasep);
        FourstateLogicTypePropagator{valueAssignp};
        FourstateLogicTypePropagator{xzAssignp};
    }

    void lowerBlockingFourstateTiming(AstNodeAssign* const valueAssignp,
                                      AstNodeAssign* const xzAssignp) {
        if (!VN_IS(valueAssignp, Assign) || !valueAssignp->timingControlp()) return;
        FileLine* const flp = valueAssignp->fileline();
        // Capture both planes before suspending, then update them after the single control.
        // Giving the cloned X/Z assignment its own control waits twice and samples its RHS late.
        AstVar* const valueTmpp = createTypedTmp(valueAssignp->rhsp());
        AstVar* const xzTmpp = createTypedTmp(xzAssignp->rhsp());
        AstAssign* const captureValuep
            = new AstAssign{flp, new AstVarRef{flp, valueTmpp, VAccess::WRITE},
                            valueAssignp->rhsp()->unlinkFrBack()};
        AstAssign* const captureXzp = new AstAssign{
            flp, new AstVarRef{flp, xzTmpp, VAccess::WRITE}, xzAssignp->rhsp()->unlinkFrBack()};
        valueAssignp->rhsp(new AstVarRef{flp, valueTmpp, VAccess::READ});
        xzAssignp->rhsp(new AstVarRef{flp, xzTmpp, VAccess::READ});
        pushDeletep(xzAssignp->timingControlp()->unlinkFrBack());
        valueAssignp->addHereThisAsNext(captureValuep);
        valueAssignp->addHereThisAsNext(captureXzp);
        FourstateLogicTypePropagator{valueAssignp};
        FourstateLogicTypePropagator{xzAssignp};
        FourstateLogicTypePropagator{captureValuep};
        FourstateLogicTypePropagator{captureXzp};
        iterate(captureValuep);
        iterate(captureXzp);
    }

    bool lowerDelayedFourstateAssignW(AstAssignW* const valueAssignp,
                                      AstAssignW* const xzAssignp) {
        AstNode* const timingControlp = valueAssignp->timingControlp();
        if (!timingControlp) return true;
        const AstDelay* const delayp = VN_CAST(timingControlp, Delay);
        if (!delayp || delayp->fallDelay()) {
            timingControlp->v3warn(
                E_UNSUPPORTED,
                "Unsupported: Multi-valued continuous assignment delays with --fourstate");
            return false;
        }

        // Delay the complete A/B encoding as one two-state value.  Delaying the planes
        // independently breaks inertial semantics: a short 0->X->1 pulse can leave an A-plane
        // event pending after the B-plane event was cancelled.  The valid bit preserves the
        // required initial X before the first delayed update reaches the internal driver.
        FileLine* const flp = valueAssignp->fileline();
        const int width = valueAssignp->rhsp()->width();
        UASSERT_OBJ(width == xzAssignp->rhsp()->width(), valueAssignp,
                    "Four-state delayed driver plane widths differ");
        const int encodedWidth = 2 * width + 1;
        AstVar* const encodedVarp = new AstVar{
            flp, VVarType::WIRE, tmpName(valueAssignp) + "__Vdelay",
            v3Global.rootp()->findBitDType(encodedWidth, encodedWidth, VSigning::UNSIGNED)};
        m_modp->addStmtsp(encodedVarp);

        AstNodeExpr* const valueRhsp = valueAssignp->rhsp()->unlinkFrBack();
        AstNodeExpr* const xzRhsp = xzAssignp->rhsp()->unlinkFrBack();
        AstNode* const controlp = valueAssignp->timingControlp()->unlinkFrBack();
        if (AstNode* const xzControlp = xzAssignp->timingControlp()) {
            pushDeletep(xzControlp->unlinkFrBack());
        }
        AstNodeExpr* const encodedRhsp = new AstConcat{flp, new AstConst{flp, AstConst::BitTrue{}},
                                                       new AstConcat{flp, xzRhsp, valueRhsp}};
        AstAssignW* const encodedAssignp = new AstAssignW{
            flp, new AstVarRef{flp, encodedVarp, VAccess::WRITE}, encodedRhsp, controlp};
        m_modp->addStmtsp(new AstAlways{encodedAssignp});

        const auto delayedPlanep = [=](const int lsb) {
            AstNodeExpr* const validp
                = new AstSel{flp, new AstVarRef{flp, encodedVarp, VAccess::READ}, 2 * width, 1};
            AstNodeExpr* const planep
                = new AstSel{flp, new AstVarRef{flp, encodedVarp, VAccess::READ}, lsb, width};
            return static_cast<AstNodeExpr*>(
                new AstCond{flp, validp, planep, createZeroOrOnesp(planep, true)});
        };
        valueAssignp->rhsp(delayedPlanep(0));
        xzAssignp->rhsp(delayedPlanep(width));
        FourstateLogicTypePropagator{encodedAssignp};
        FourstateLogicTypePropagator{valueAssignp};
        FourstateLogicTypePropagator{xzAssignp};
        return true;
    }

    AstNodeExpr* snapshotDynamicLvalueIndex(AstNodeExpr* const indexp) {
        if (isFourstate(indexp)) return getFourstateExpressionValue(indexp, true);
        if (indexp->isPure()) return indexp->cloneTree(false);
        // Bounds, value and X/Z writes share one evaluation of an impure index.
        AstVar* const indexVarp = createTmp(indexp);
        addPrecalculation(new AstAssign{
            indexp->fileline(), new AstVarRef{indexp->fileline(), indexVarp, VAccess::WRITE},
            indexp->cloneTree(false)});
        return new AstVarRef{indexp->fileline(), indexVarp, VAccess::READ};
    }

    bool lowerDynamicFourstateArrayLvalue(AstNodeAssign* const nodep) {
        AstNodeExpr* const lhsp = nodep->lhsp();
        AstNodeExpr* fromp = lhsp;
        while (true) {
            if (AstSel* const outerSelp = VN_CAST(fromp, Sel)) {
                fromp = outerSelp->fromp();
            } else if (AstMemberSel* const memberp = VN_CAST(fromp, MemberSel)) {
                fromp = memberp->fromp();
            } else {
                break;
            }
        }
        AstArraySel* const selp = VN_CAST(fromp, ArraySel);
        if (!selp) return false;
        // For array[constant][dynamic_bit], the packed dynamic selection owns the invalid-index
        // semantics. Let lowerDynamicFourstateLvalue split that outer selection directly.
        if (lhsp != selp && VN_IS(selp->bitp(), Const)) {
            if (const AstSel* const outerSelp = VN_CAST(lhsp, Sel)) {
                V3Number maxLsb{outerSelp->fileline(), 32,
                                static_cast<uint32_t>(outerSelp->fromp()->width()
                                                      - outerSelp->width())};
                if (isFourstate(outerSelp->lsbp())
                    || !V3Unknown::isStaticlyGte(maxLsb, outerSelp->lsbp())) {
                    return false;
                }
            }
        }
        AstNodeExpr* basep = selp;
        while (AstArraySel* const arraySelp = VN_CAST(basep, ArraySel)) {
            basep = arraySelp->fromp();
        }
        if (!(VN_IS(basep, NodeVarRef) || VN_IS(basep, MemberSel))) return false;
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const indexValuep = snapshotDynamicLvalueIndex(selp->bitp());
        AstNodeExpr* packedLsbValuep = nullptr;
        AstNodeExpr* packedInvalidp = nullptr;
        if (const AstSel* const outerSelp = VN_CAST(lhsp, Sel)) {
            V3Number maxLsb{flp, 32, static_cast<uint32_t>(outerSelp->fromp()->width()
                                                          - outerSelp->width())};
            if (isFourstate(outerSelp->lsbp())) {
                packedLsbValuep = getFourstateExpressionValue(outerSelp->lsbp(), true);
                packedInvalidp
                    = new AstRedOr{flp, getFourstateExpressionXZ(outerSelp->lsbp(), true)};
            } else if (!V3Unknown::isStaticlyGte(maxLsb, outerSelp->lsbp())) {
                if (outerSelp->lsbp()->isPure()) {
                    packedLsbValuep = outerSelp->lsbp()->cloneTree(false);
                } else {
                    AstVar* const lsbVarp = createTmp(outerSelp->lsbp());
                    addPrecalculation(new AstAssign{
                        flp, new AstVarRef{flp, lsbVarp, VAccess::WRITE},
                        outerSelp->lsbp()->cloneTree(false)});
                    packedLsbValuep = new AstVarRef{flp, lsbVarp, VAccess::READ};
                }
            }
            if (packedLsbValuep) {
                AstNodeExpr* const outOfRangep = newIndexOutOfRange(
                    flp, maxLsb.toUInt(), packedLsbValuep->cloneTree(false));
                packedInvalidp = packedInvalidp
                                     ? static_cast<AstNodeExpr*>(
                                           new AstOr{flp, packedInvalidp, outOfRangep})
                                     : outOfRangep;
            }
        }
        AstNodeAssign* const valueAssignp = nodep->cloneTree(false);
        AstNodeAssign* const xzAssignp = nodep->cloneTree(false);
        pushDeletep(valueAssignp->lhsp()->unlinkFrBack());
        pushDeletep(valueAssignp->rhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->rhsp()->unlinkFrBack());

        AstNodeExpr* const valueLhsp
            = lhsp == selp
                  ? newDynamicLvaluePlaneArraySel(selp, indexValuep->cloneTree(false), false)
                  : newDynamicLvaluePlaneSelection(lhsp, selp, indexValuep->cloneTree(false),
                                                   false, packedLsbValuep);
        AstNodeExpr* invalidp = newArraySelInvalid(selp, indexValuep);
        if (packedInvalidp) invalidp = new AstOr{flp, invalidp, packedInvalidp};
        AstNodeExpr* const xzLhsp
            = lhsp == selp ? newDynamicLvaluePlaneArraySel(selp, indexValuep, true)
                           : newDynamicLvaluePlaneSelection(lhsp, selp, indexValuep, true,
                                                           packedLsbValuep);
        if (packedLsbValuep) pushDeletep(packedLsbValuep);
        valueAssignp->lhsp(valueLhsp);
        valueAssignp->rhsp(getFourstateExpressionValue(nodep->rhsp()));
        valueAssignp->dtypeFrom(valueLhsp);
        xzAssignp->lhsp(xzLhsp);
        xzAssignp->rhsp(getFourstateExpressionXZ(nodep->rhsp()));
        xzAssignp->dtypeFrom(xzLhsp);
        valueAssignp->addNextHere(xzAssignp);

        AstIf* const ifp = new AstIf{flp, new AstNot{flp, invalidp}, valueAssignp};
        FourstateLogicTypePropagator{ifp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(ifp);
        iterate(ifp);
        return true;
    }

    bool lowerDynamicFourstateTwostateFieldLvalue(AstNodeAssign* const nodep) {
        // A two-state packed field selected from a split aggregate stores its value in the A
        // plane and must keep the corresponding B-plane bits zero.  Do not duplicate the RHS for
        // that B-plane write -- clear the selected bits directly, which also removes X left by an
        // uninitialized enclosing aggregate without growing a large UVM AST substantially.
        AstNodeExpr* const lhsp = nodep->lhsp();
        AstNodeExpr* fromp = lhsp;
        while (AstSel* const outerSelp = VN_CAST(fromp, Sel)) fromp = outerSelp->fromp();
        AstArraySel* const selp = VN_CAST(fromp, ArraySel);
        if (!selp) return false;
        AstNodeExpr* basep = selp;
        while (AstArraySel* const arraySelp = VN_CAST(basep, ArraySel)) {
            basep = arraySelp->fromp();
        }
        if (!(VN_IS(basep, NodeVarRef) || VN_IS(basep, MemberSel))) return false;
        AstVar* const baseVarp = VN_IS(basep, NodeVarRef) ? VN_AS(basep, NodeVarRef)->varp()
                                                         : VN_AS(basep, MemberSel)->varp();
        if (!getValuePartVarp(baseVarp)) return false;

        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const indexValuep = snapshotDynamicLvalueIndex(selp->bitp());
        AstNodeAssign* const valueAssignp = nodep->cloneTree(false);
        AstNodeAssign* const xzAssignp = nodep->cloneTree(false);
        pushDeletep(valueAssignp->lhsp()->unlinkFrBack());
        pushDeletep(valueAssignp->rhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->rhsp()->unlinkFrBack());

        AstNodeExpr* const valueLhsp
            = lhsp == selp
                  ? newDynamicLvaluePlaneArraySel(selp, indexValuep->cloneTree(false), false)
                  : newDynamicLvaluePlaneSelection(lhsp, selp, indexValuep->cloneTree(false),
                                                   false);
        AstNodeExpr* const xzLhsp
            = lhsp == selp ? newDynamicLvaluePlaneArraySel(selp, indexValuep, true)
                           : newDynamicLvaluePlaneSelection(lhsp, selp, indexValuep, true);
        AstNodeExpr* const valueRhsp = isFourstate(nodep->rhsp())
                                           ? getTwoStateCast(nodep->rhsp())
                                           : nodep->rhsp()->cloneTree(false);
        valueAssignp->lhsp(valueLhsp);
        valueAssignp->rhsp(valueRhsp);
        valueAssignp->dtypeFrom(valueLhsp);
        xzAssignp->lhsp(xzLhsp);
        xzAssignp->rhsp(createZeroOrOnesp(nodep->lhsp()));
        xzAssignp->dtypeFrom(xzLhsp);
        valueAssignp->addNextHere(xzAssignp);

        AstIf* const ifp = new AstIf{
            flp, new AstNot{flp, newArraySelInvalid(selp, indexValuep->cloneTree(false))},
            valueAssignp};
        FourstateLogicTypePropagator{ifp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(ifp);
        iterate(ifp);
        return true;
    }

    bool lowerDynamicFourstateContainerLvalue(AstNodeAssign* const nodep) {
        AstCMethodHard* const methodp = VN_CAST(nodep->lhsp(), CMethodHard);
        if (!methodp
            || (methodp->method() != VCMethod::ARRAY_AT_WRITE
                && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK)
            || !methodp->pinsp() || methodp->pinsp()->nextp()) {
            return false;
        }
        FileLine* const flp = nodep->fileline();
        AstNodeAssign* const valueAssignp = nodep->cloneTree(false);
        AstNodeAssign* const xzAssignp = nodep->cloneTree(false);
        pushDeletep(valueAssignp->lhsp()->unlinkFrBack());
        pushDeletep(valueAssignp->rhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->rhsp()->unlinkFrBack());

        AstCMethodHard* const valueLhsp = newFourstateContainerMethodPlane(methodp, false);
        AstCMethodHard* const xzLhsp = newFourstateContainerMethodPlane(methodp, true);
        valueAssignp->lhsp(valueLhsp);
        valueAssignp->rhsp(getFourstateExpressionValue(nodep->rhsp()));
        valueAssignp->dtypeFrom(valueLhsp);
        xzAssignp->lhsp(xzLhsp);
        xzAssignp->rhsp(getFourstateExpressionXZ(nodep->rhsp()));
        xzAssignp->dtypeFrom(xzLhsp);
        valueAssignp->addNextHere(xzAssignp);

        AstNode* replacementp = valueAssignp;
        if (isFourstate(methodp->pinsp())) {
            replacementp = new AstIf{
                flp,
                new AstLogNot{flp,
                              new AstRedOr{flp, getFourstateExpressionXZ(methodp->pinsp(), true)}},
                valueAssignp};
        }
        FourstateLogicTypePropagator{replacementp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(replacementp);
        iterate(replacementp);
        return true;
    }

    bool lowerDynamicAssocLvalue(AstNodeAssign* const nodep) {
        AstAssocSel* const selp = VN_CAST(nodep->lhsp(), AssocSel);
        if (!selp || !isFourstate(selp->bitp())) return false;
        FileLine* const flp = nodep->fileline();
        // An invalid write still evaluates its RHS. Capture side effects outside the guard.
        if (!nodep->rhsp()->isPure()) {
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            AstVar* const tmpp = createTypedTmp(rhsp);
            addPrecalculation(new AstAssign{flp, new AstVarRef{flp, tmpp, VAccess::WRITE}, rhsp});
            nodep->rhsp(new AstVarRef{flp, tmpp, VAccess::READ});
            FourstateLogicTypePropagator{nodep->rhsp()};
        }
        const bool split = needsSplitting(selp->fromp()->dtypep());
        AstNodeAssign* const valueAssignp = nodep->cloneTree(false);
        AstNodeAssign* const xzAssignp = split ? nodep->cloneTree(false) : nullptr;
        pushDeletep(valueAssignp->lhsp()->unlinkFrBack());
        pushDeletep(valueAssignp->rhsp()->unlinkFrBack());
        if (xzAssignp) {
            pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
            pushDeletep(xzAssignp->rhsp()->unlinkFrBack());
        }

        AstAssocSel* const valueLhsp
            = new AstAssocSel{flp, getFourstateExpressionValue(selp->fromp(), false),
                              getSharedContainerArgument(selp->bitp())};
        valueLhsp->dtypep(twoStatePlaneDType(selp->dtypep()));
        valueAssignp->lhsp(valueLhsp);
        valueAssignp->rhsp(split ? getFourstateExpressionValue(nodep->rhsp())
                                 : getSharedContainerArgument(nodep->rhsp()));
        valueAssignp->dtypeFrom(valueLhsp);
        if (xzAssignp) {
            AstAssocSel* const xzLhsp
                = new AstAssocSel{flp, getFourstateExpressionXZ(selp->fromp(), false),
                                  getSharedContainerArgument(selp->bitp())};
            xzLhsp->dtypep(twoStatePlaneDType(selp->dtypep()));
            xzAssignp->lhsp(xzLhsp);
            xzAssignp->rhsp(getFourstateExpressionXZ(nodep->rhsp()));
            xzAssignp->dtypeFrom(xzLhsp);
            valueAssignp->addNextHere(xzAssignp);
        }

        AstIf* const replacementp = new AstIf{
            flp,
            new AstLogNot{flp, new AstRedOr{flp, getFourstateExpressionXZ(selp->bitp(), true)}},
            valueAssignp};
        FourstateLogicTypePropagator{replacementp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(replacementp);
        iterate(replacementp);
        return true;
    }

    bool lowerDynamicTwostateLvalue(AstNodeAssign* const nodep) {
        AstNodeExpr* arraySelCandidatep = nodep->lhsp();
        while (true) {
            if (AstSel* const outerSelp = VN_CAST(arraySelCandidatep, Sel)) {
                arraySelCandidatep = outerSelp->fromp();
            } else if (AstMemberSel* const memberp = VN_CAST(arraySelCandidatep, MemberSel)) {
                arraySelCandidatep = memberp->fromp();
            } else {
                break;
            }
        }
        if (VN_IS(arraySelCandidatep, ArraySel)) {
            std::vector<AstArraySel*> selections;
            for (AstArraySel* selp = VN_CAST(arraySelCandidatep, ArraySel); selp;
                 selp = VN_CAST(selp->fromp(), ArraySel)) {
                selections.push_back(selp);
            }
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* invalidp = nullptr;
            // Evaluate indices from the innermost fixed-array dimension outward, matching source
            // order. Combine all checks into one guard so multidimensional writes add only one
            // runtime branch and do not grow a nest of AstIf nodes.
            for (auto it = selections.rbegin(); it != selections.rend(); ++it) {
                AstArraySel* const selp = *it;
                if (needsSplitting(selp->fromp()->dtypep())) return false;
                if (isArraySelpHandled(selp) || !isFourstate(selp->bitp())) continue;
                AstNodeExpr* const indexValuep
                    = getFourstateExpressionValue(selp->bitp(), true);
                AstNodeExpr* const thisInvalidp = newArraySelInvalid(selp, indexValuep);
                invalidp = invalidp ? static_cast<AstNodeExpr*>(
                                        new AstOr{flp, invalidp, thisInvalidp})
                                    : thisInvalidp;
                pushDeletep(selp->bitp()->unlinkFrBack());
                selp->bitp(indexValuep);
                setArraySelpHandled(selp);
                setTwostate(selp);
            }
            if (!invalidp) return false;

            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            AstIf* const ifp = new AstIf{flp, new AstNot{flp, invalidp}, nodep};
            FourstateLogicTypePropagator{ifp};
            // The guarded destination is a two-state element even when an enclosing packed
            // selection inherited four-state metadata from its index subtree.  Keep the complete
            // lvalue two-state on the recursive visit; otherwise it is split into A/B writes and
            // the synthetic B write tries to index an all-zero scalar as an unpacked array.
            setTwostate(nodep->lhsp());
            relinker.relink(ifp);
            iterate(ifp);
            return true;
        }

        AstSel* const selp = VN_CAST(nodep->lhsp(), Sel);
        if (!selp || needsSplitting(selp->fromp()->dtypep()) || isSelpHandled(selp)) return false;

        FileLine* const flp = nodep->fileline();
        V3Number maxLsb{flp, 32, static_cast<uint32_t>(selp->fromp()->width() - selp->width())};
        // A narrow index may prove that every 0/1 value is in range, but a four-state index can
        // still be X/Z.  Such a write must be ignored rather than letting the expression visitor
        // turn the lvalue selection into a conditional rvalue.
        if (!isFourstate(selp->lsbp()) && V3Unknown::isStaticlyGte(maxLsb, selp->lsbp())) {
            return false;
        }

        AstNodeExpr* indexValuep = nullptr;
        AstNodeExpr* indexXzp = nullptr;
        if (isFourstate(selp->lsbp())) {
            indexValuep = getFourstateExpressionValue(selp->lsbp(), true);
            indexXzp = getFourstateExpressionXZ(selp->lsbp(), true);
        } else if (selp->lsbp()->isPure()) {
            indexValuep = selp->lsbp()->cloneTree(false);
        } else {
            AstVar* const indexVarp = createTmp(selp->lsbp());
            addPrecalculation(new AstAssign{flp, new AstVarRef{flp, indexVarp, VAccess::WRITE},
                                            selp->lsbp()->cloneTree(false)});
            indexValuep = new AstVarRef{flp, indexVarp, VAccess::READ};
        }

        AstNodeExpr* invalidp
            = newIndexOutOfRange(flp, maxLsb.toUInt(), indexValuep->cloneTree(false));
        if (indexXzp) invalidp = new AstOr{flp, new AstRedOr{flp, indexXzp}, invalidp};
        pushDeletep(selp->lsbp()->unlinkFrBack());
        selp->lsbp(indexValuep);
        setSelpHandled(selp);
        setTwostate(selp);

        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        AstIf* const ifp = new AstIf{flp, new AstNot{flp, invalidp}, nodep};
        FourstateLogicTypePropagator{ifp};
        setTwostate(nodep->lhsp());
        relinker.relink(ifp);
        iterate(ifp);
        return true;
    }

    bool lowerDynamicFourstateLvalue(AstNodeAssign* const nodep) {
        if (lowerDynamicFourstateContainerLvalue(nodep)) return true;
        if (lowerDynamicFourstateArrayLvalue(nodep)) return true;
        AstSel* const selp = VN_CAST(nodep->lhsp(), Sel);
        if (!selp || !simpleFourstateLvalueVarp(selp->fromp())) {
            return false;
        }

        FileLine* const flp = nodep->fileline();
        AstNodeExpr* lsbValuep = nullptr;
        AstNodeExpr* lsbXzp = nullptr;
        if (isFourstate(selp->lsbp())) {
            lsbValuep = getFourstateExpressionValue(selp->lsbp(), true);
            lsbXzp = getFourstateExpressionXZ(selp->lsbp(), true);
        } else if (selp->lsbp()->isPure()) {
            lsbValuep = selp->lsbp()->cloneTree(false);
        } else {
            AstVar* const lsbVarp = createTmp(selp->lsbp());
            addPrecalculation(new AstAssign{flp, new AstVarRef{flp, lsbVarp, VAccess::WRITE},
                                            selp->lsbp()->cloneTree(false)});
            lsbValuep = new AstVarRef{flp, lsbVarp, VAccess::READ};
        }
        AstNodeExpr* invalidp = newIndexOutOfRange(
            flp, static_cast<uint32_t>(selp->fromp()->width() - selp->width()),
            lsbValuep->cloneTree(false));
        if (lsbXzp) { invalidp = new AstOr{flp, new AstRedOr{flp, lsbXzp}, invalidp}; }

        AstNodeAssign* const valueAssignp = nodep->cloneTree(false);
        AstNodeAssign* const xzAssignp = nodep->cloneTree(false);
        pushDeletep(valueAssignp->lhsp()->unlinkFrBack());
        pushDeletep(valueAssignp->rhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
        pushDeletep(xzAssignp->rhsp()->unlinkFrBack());

        AstSel* const valueLhsp
            = newDynamicLvaluePlaneSel(selp, lsbValuep->cloneTree(false), false);
        AstSel* const xzLhsp = newDynamicLvaluePlaneSel(selp, lsbValuep, true);
        valueAssignp->lhsp(valueLhsp);
        valueAssignp->rhsp(getFourstateExpressionValue(nodep->rhsp()));
        valueAssignp->dtypeFrom(valueLhsp);
        xzAssignp->lhsp(xzLhsp);
        xzAssignp->rhsp(getFourstateExpressionXZ(nodep->rhsp()));
        xzAssignp->dtypeFrom(xzLhsp);
        valueAssignp->addNextHere(xzAssignp);

        AstIf* const ifp = new AstIf{flp, new AstNot{flp, invalidp}, valueAssignp};
        FourstateLogicTypePropagator{ifp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(ifp);
        iterate(ifp);
        return true;
    }

    // VISITORS
    void visit(AstNodeAssign* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        // Procedural statements execute in sequence, so their expression temporaries can be
        // reused. Every continuous assignment remains live concurrently; recycling one of its
        // temporaries into another AstAssignW creates multiple combinational drivers and can
        // corrupt four-state net resolution.
        TmpVarsReleaser tmpVarsReleaser{*this, !VN_IS(nodep, AssignW)};
        // Splitting an NBA into value and X/Z assignments must not evaluate a class receiver
        // twice. Capture the complete receiver expression before either plane is generated;
        // V3Timing later gives each scheduled update its own copy of this handle.
        const bool extractCoverage = isPureConditionalCoverage(nodep->rhsp());
        if (extractCoverage) {
            extractConditionalCoverage(nodep->rhsp());
            FourstateLogicTypePropagator{nodep->rhsp()};
        }
        if (VN_IS(nodep, AssignDly) && isFourstate(nodep->lhsp())) {
            if (AstMemberSel* const memberp = dynamicMemberLvaluep(nodep->lhsp())) {
                AstNodeExpr* const receiverp = memberp->fromp()->unlinkFrBack();
                AstVar* const receiverVarp = createTypedTmp(receiverp);
                memberp->fromp(
                    new AstVarRef{receiverp->fileline(), receiverVarp, VAccess::READ});
                addPrecalculation(new AstAssign{
                    receiverp->fileline(),
                    new AstVarRef{receiverp->fileline(), receiverVarp, VAccess::WRITE}, receiverp});
            }
        }
        if (lowerDynamicAssocLvalue(nodep)) return;
        if (lowerDynamicTwostateLvalue(nodep)) return;
        // A packed struct can contain a two-state field. Its selection is still marked
        // four-state because it is reached through a split packed aggregate, even though the
        // selected field itself does not need splitting. Such a write updates its value plane and
        // clears the corresponding X/Z-plane bits.
        if (isFourstate(nodep->lhsp()) && !needsSplitting(nodep->lhsp()->dtypep())) {
            if (lowerDynamicFourstateTwostateFieldLvalue(nodep)) return;
            if (AstVar* const lhsVarp = simpleFourstateLvalueVarp(nodep->lhsp());
                lhsVarp && getValuePartVarp(lhsVarp)) {
                // Coverage can expose a constant select of a two-state member in a packed struct
                // whose other members require A/B splitting.  Update the value plane and clear
                // the selected X/Z-plane bits; an uninitialized enclosing struct starts as X.
                const bool dpiOpenCReset
                    = VN_IS(nodep->rhsp(), CReset)
                      && (lhsVarp->isDpiOpenArray()
                          || (m_currentFTaskp && m_currentFTaskp->dpiOpenChild()));
                AstNodeAssign* const xzAssignp = dpiOpenCReset ? nullptr : nodep->cloneTree(false);
                if (xzAssignp) {
                    pushDeletep(xzAssignp->lhsp()->unlinkFrBack());
                    pushDeletep(xzAssignp->rhsp()->unlinkFrBack());
                    AstNodeExpr* const xzLhsp = getFourstateExpressionXZ(nodep->lhsp());
                    xzAssignp->lhsp(xzLhsp);
                    xzAssignp->rhsp(createZeroOrOnesp(nodep->lhsp()));
                    xzAssignp->dtypeFrom(xzLhsp);
                }

                AstNodeExpr* const newLhsp = getFourstateExpressionValue(nodep->lhsp());
                AstNodeExpr* const newRhsp = isFourstate(nodep->rhsp())
                                                 ? getTwoStateCast(nodep->rhsp())
                                                 : nodep->rhsp()->cloneTree(false);
                pushDeletep(nodep->lhsp()->unlinkFrBack());
                pushDeletep(nodep->rhsp()->unlinkFrBack());
                nodep->lhsp(newLhsp);
                nodep->rhsp(newRhsp);
                nodep->dtypeFrom(newLhsp);
                if (xzAssignp) {
                    nodep->addNextHere(xzAssignp);
                    lowerBlockingFourstateTiming(nodep, xzAssignp);
                }
                iterateChildren(nodep);
                return;
            }
        }
        if (isFourstate(nodep->lhsp()) && needsSplitting(nodep->lhsp()->dtypep())) {
            AstVar* const lhsVarp = simpleFourstateLvalueVarp(nodep->lhsp());
            if (VL_UNLIKELY(!lhsVarp)) {
                if (lowerDynamicFourstateLvalue(nodep)) return;
                nodep->v3warn(E_UNSUPPORTED, "Unsupported: Fourstate LHS other than a simple "
                                             "variable or constant selection with --fourstate");
                return;
            }
            // A DPI open-array output is written by the imported function through both the A and
            // B plane pointers.  Its CReset carries the placeholder open-array dtype (width zero),
            // so cloning that reset into the B plane would create a scalar width-zero assignment
            // to an unpacked array.  Do not initialize that output plane before the DPI call.
            const bool dpiOpenCReset
                = VN_IS(nodep->rhsp(), CReset)
                  && (lhsVarp->isDpiOpenArray()
                      || (m_currentFTaskp && m_currentFTaskp->dpiOpenChild()));
            AstNodeAssign* const assignXZp = dpiOpenCReset ? nullptr : nodep->cloneTree(false);
            if (assignXZp) {
                pushDeletep(assignXZp->lhsp()->unlinkFrBack());
                pushDeletep(assignXZp->rhsp()->unlinkFrBack());
                AstNodeExpr* const newLhsp = getFourstateExpressionXZ(nodep->lhsp());
                assignXZp->lhsp(newLhsp);
                assignXZp->rhsp(getFourstateExpressionXZ(nodep->rhsp()));
                assignXZp->dtypeFrom(newLhsp);
                nodep->addNextHere(assignXZp);
            }
            {
                AstNodeExpr* const newRhsp = getFourstateExpressionValue(nodep->rhsp());
                AstNodeExpr* const newLhsp = getFourstateExpressionValue(nodep->lhsp());
                pushDeletep(nodep->lhsp()->unlinkFrBack());
                pushDeletep(nodep->rhsp()->unlinkFrBack());
                nodep->lhsp(newLhsp);
                nodep->rhsp(newRhsp);
                nodep->dtypeFrom(newLhsp);
            }
            if (assignXZp) lowerBlockingFourstateTiming(nodep, assignXZp);
            if (AstAssignW* const assignWValuep = VN_CAST(nodep, AssignW)) {
                UASSERT_OBJ(assignXZp, nodep, "Continuous assignment unexpectedly lacks B plane");
                AstAssignW* const assignWXzp = VN_AS(assignXZp, AssignW);
                if (AstStrengthSpec* const strengthp = assignWValuep->strengthSpecp()) {
                    assignWValuep->fourstateStrength0(strengthp->strength0());
                    assignWValuep->fourstateStrength1(strengthp->strength1());
                    assignWXzp->fourstateStrength0(strengthp->strength0());
                    assignWXzp->fourstateStrength1(strengthp->strength1());
                    // The strengths describe a logical A/B driver, not either two-state
                    // plane in isolation. The scoped resolver consumes the metadata.
                    VL_DO_DANGLING(pushDeletep(strengthp->unlinkFrBack()), strengthp);
                    if (AstStrengthSpec* const xzStrengthp = assignWXzp->strengthSpecp()) {
                        VL_DO_DANGLING(pushDeletep(xzStrengthp->unlinkFrBack()), xzStrengthp);
                    }
                }
                if (!lowerDelayedFourstateAssignW(assignWValuep, assignWXzp)) return;
                // Keep packed selections on module ports selected until hierarchy aliases are
                // resolved.  Lifting one field to a whole-port driver fills every other bit with
                // Z; after pin reconnection that whole assignment can overwrite disjoint fields
                // driven through child output ports.  Non-port nets are fully visible here and
                // can still use the compact whole-vector resolver.
                if (!lhsVarp->isIO()) liftPackedAssignWDriver(assignWValuep, assignWXzp);
                const AssignWTarget conflictTarget = assignWTarget(assignWValuep->lhsp(), lhsVarp);
                const uint32_t driverId = ++m_assignWDriverId;
                assignWValuep->fourstateNetDriverId(driverId);
                assignWValuep->fourstateNetDriverPlane(1);
                assignWXzp->fourstateNetDriverId(driverId);
                assignWXzp->fourstateNetDriverPlane(2);
                assignWConflictResolution(conflictTarget, assignWValuep, assignWXzp);
            }
        } else if (isFourstate(nodep->rhsp())) {
            AstNodeExpr* const newRhsp = getTwoStateCast(nodep->rhsp());
            pushDeletep(nodep->rhsp()->unlinkFrBack());
            nodep->rhsp(newRhsp);
        }
        iterateChildren(nodep);
    }
    void visit(AstRelease* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};
        AstNodeExpr* const oldLhsp = nodep->lhsp();
        if (!isFourstate(oldLhsp)) {
            iterateChildren(nodep);
            return;
        }

        AstRelease* const xzReleasep
            = needsSplitting(oldLhsp->dtypep())
                  ? new AstRelease{nodep->fileline(), getFourstateExpressionXZ(oldLhsp)}
                  : nullptr;
        AstNodeExpr* const valueLhsp = getFourstateExpressionValue(oldLhsp);
        pushDeletep(oldLhsp->unlinkFrBack());
        nodep->lhsp(valueLhsp);
        if (xzReleasep) nodep->addNextHere(xzReleasep);
    }
    void visit(AstStmtExpr* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};
        if (AstCMethodHard* const methodp = VN_CAST(nodep->exprp(), CMethodHard)) {
            if (AstArraySel* const selp = VN_CAST(methodp->fromp(), ArraySel);
                selp && isFourstate(selp->bitp())) {
                // A mutating method cannot use a conditional aggregate as its receiver. Guard
                // the call instead, so an X/Z or out-of-range fixed-array index has no side
                // effect and the generated C++ never copies the selected container.
                AstNodeExpr* const invalidp = lowerFourstateArrayIndex(selp);
                VNRelinker relinker;
                nodep->unlinkFrBack(&relinker);
                AstIf* const ifp
                    = new AstIf{nodep->fileline(), new AstNot{nodep->fileline(), invalidp}, nodep};
                FourstateLogicTypePropagator{ifp};
                relinker.relink(ifp);
                iterate(ifp);
                return;
            }
            if (methodp->method() == VCMethod::RANDOMIZE_TXN_SAVE && methodp->pinsp()
                && !methodp->pinsp()->nextp() && isFourstate(methodp->pinsp())) {
                // A randomization checkpoint must retain both halves of split four-state
                // storage. Casting the argument to its two-state value would create an rvalue
                // (which VlRandomizeTxn::save cannot accept) and would lose X/Z on rollback.
                AstCMethodHard* const xzMethodp = methodp->cloneTree(false);
                AstNodeExpr* const oldp = methodp->pinsp()->unlinkFrBack();
                pushDeletep(xzMethodp->pinsp()->unlinkFrBackWithNext());
                methodp->addPinsp(getFourstateExpressionValue(oldp, false));
                xzMethodp->addPinsp(getFourstateExpressionXZ(oldp, false));
                pushDeletep(oldp);
                FourstateLogicTypePropagator{methodp};
                FourstateLogicTypePropagator{xzMethodp};
                nodep->addNextHere(new AstStmtExpr{nodep->fileline(), xzMethodp});
                iterateChildren(nodep);
                return;
            }
        }
        auto isFourState = [nodep]() -> bool {
            if (AstNodeFTaskRef* const taskRefp = VN_CAST(nodep->exprp(), NodeFTaskRef)) {
                return isFourstate(taskRefp) && !isFTaskRefHandled(taskRefp);
            }
            return isFourstate(nodep->exprp());
        };
        if (isFourState()) {
            AstNodeExpr* const exprp = nodep->exprp()->unlinkFrBack();
            pushDeletep(exprp);
            nodep->exprp(getFourstateExpressionValue(exprp));
            AstNodeExpr* const newXzp = getFourstateExpressionXZ(exprp);
            iterateChildren(newXzp);
            AstStmtExpr* const newStmtExprp = new AstStmtExpr{nodep->fileline(), newXzp};
            nodep->addNextHere(newStmtExprp);
        }
        iterateChildren(nodep);
    }
    void visit(AstCMethodHard* const nodep) override {
        if (isFourstate(nodep)) return;
        if (AstArraySel* const selp = VN_CAST(nodep->fromp(), ArraySel);
            selp && isFourstate(selp->bitp())
            && VN_IS(nodep->dtypep()->skipRefp(), BasicDType)) {
            // Scalar-returning methods such as pop_front and size must not touch an arbitrary
            // container when the fixed-array index contains X/Z. AstCond preserves lazy
            // evaluation, while the valid path performs only the normal method call.
            AstNodeExpr* invalidp = nullptr;
            if (needsSplitting(selp->dtypep())) {
                AstNodeExpr* const receiverp = getFourstateContainerReceiver(selp, false);
                const auto invalidIt = m_arraySelInvalidps.find(selp);
                UASSERT_OBJ(invalidIt != m_arraySelInvalidps.end(), nodep,
                            "Dynamic aggregate selection lacks an invalid-index condition");
                invalidp = invalidIt->second->cloneTree(false);
                AstNodeExpr* const oldReceiverp = nodep->fromp()->unlinkFrBack();
                nodep->fromp(receiverp);
                pushDeletep(oldReceiverp);
            } else {
                invalidp = lowerFourstateArrayIndex(selp);
            }
            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            AstCond* const condp = new AstCond{nodep->fileline(), invalidp,
                                               createZeroOrOnesp(nodep), nodep};
            FourstateLogicTypePropagator{condp};
            relinker.relink(condp);
            iterate(condp);
            return;
        }
        // A filter can return a two-state queue (for example a queue of class handles) while
        // its predicate reads four-state members.  Lower that repeatedly evaluated predicate
        // in place and keep any helper statements inside the lambda expression.
        if (isFourstateContainerFilterPredicateMethod(nodep->method()) && nodep->withp()) {
            AstNode* precalculationsp = nullptr;
            {
                VL_RESTORER(m_expressionPrecalculationpp);
                VL_RESTORER(m_filterPredicateMethodp);
                VL_RESTORER(m_filterPredicateWithp);
                m_expressionPrecalculationpp = &precalculationsp;
                m_filterPredicateMethodp = nodep;
                m_filterPredicateWithp = nodep->withp();
                AstNodeExpr* const predicatep = VN_AS(nodep->withp()->exprp(), NodeExpr);
                const AstWith* const fourstateWithp
                    = nodep->fromp() && needsSplitting(nodep->fromp()->dtypep())
                          ? nodep->withp()
                          : nullptr;
                FourstateLogicTypePropagator{predicatep, fourstateWithp};
                if (isFourstate(predicatep)) {
                    AstNodeExpr* const loweredp = getTruthExpr(predicatep);
                    predicatep->replaceWith(loweredp);
                    pushDeletep(predicatep);
                } else {
                    iterate(predicatep);
                }
            }
            if (precalculationsp) {
                AstNodeExpr* const resultp
                    = VN_AS(nodep->withp()->exprp()->unlinkFrBack(), NodeExpr);
                nodep->withp()->addExprp(
                    new AstExprStmt{nodep->fileline(), precalculationsp, resultp});
            }
        }
        if (nodep->fromp() && needsSplitting(nodep->fromp()->dtypep())) {
            AstNodeExpr* const oldp = nodep->fromp()->unlinkFrBack();
            nodep->fromp(getFourstateContainerReceiver(oldp, false));
            pushDeletep(oldp);
            FourstateLogicTypePropagator{nodep};
        }
        for (AstNodeExpr* pinp = nodep->pinsp(); pinp; pinp = VN_CAST(pinp->nextp(), NodeExpr)) {
            if (!isFourstate(pinp)) continue;
            AstNodeExpr* const newp
                = nodep->method() == VCMethod::RANDOMIZER_WRITE_VAR && pinp == nodep->pinsp()
                      ? getFourstateExpressionValue(pinp, false)
                      : getTwoStateCast(pinp);
            pinp->replaceWith(newp);
            pushDeletep(pinp);
            pinp = newp;
        }
        iterateChildren(nodep);
    }
    void visit(AstRand* const nodep) override {
        AstNodeExpr* const seedp = nodep->seedp();
        if (seedp && isFourstate(seedp)) {
            if (nodep->urandom()) {
                AstNodeExpr* const newp = getTwoStateCast(seedp);
                pushDeletep(seedp->unlinkFrBack());
                nodep->seedp(newp);
            } else {
                // $random(seed) updates its seed argument. Pass the writable value plane and
                // clear the X/Z plane before the call so the updated seed remains known.
                addPrecalculation(new AstAssign{seedp->fileline(),
                                                getFourstateExpressionXZ(seedp),
                                                createZeroOrOnesp(seedp)});
                AstNodeExpr* const newp = getFourstateExpressionValue(seedp);
                pushDeletep(seedp->unlinkFrBack());
                nodep->seedp(newp);
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstURandomRange* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const oldp = nodep->lhsp()->unlinkFrBack();
            nodep->lhsp(getTwoStateCast(oldp));
            pushDeletep(oldp);
        }
        if (isFourstate(nodep->rhsp())) {
            AstNodeExpr* const oldp = nodep->rhsp()->unlinkFrBack();
            nodep->rhsp(getTwoStateCast(oldp));
            pushDeletep(oldp);
        }
        iterateChildren(nodep);
    }
    void visit(AstAssocSel* const nodep) override {
        if (isFourstate(nodep)) return;
        if (!isFourstate(nodep->bitp())) {
            iterateChildren(nodep);
            return;
        }
        const AstNode* const basep = AstArraySel::baseFromp(nodep, true);
        if (const AstNodeVarRef* const refp = VN_CAST(basep, NodeVarRef)) {
            if (refp->access().isWriteOrRW()) {
                AstNodeExpr* const oldp = nodep->bitp()->unlinkFrBack();
                nodep->bitp(getTwoStateCast(oldp));
                pushDeletep(oldp);
                iterateChildren(nodep);
                return;
            }
        }
        // A two-state element still observes the array's default for an X/Z key.  Simply
        // casting the key to two-state can accidentally read an existing element at zero.
        AstNodeExpr* const newp = getFourstateExpressionAssocSelHandler(nodep, false);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
        FourstateLogicTypePropagator{newp};
        iterate(newp);
    }
    void visit(AstArraySel* const nodep) override {
        if (isFourstate(nodep)) return;
        if (needsSplitting(nodep->fromp()->dtypep())) {
            // Widthing can fold an explicit cast to a two-state enum into the ArraySel itself.
            // The selected expression is then two-state even though its hierarchical source
            // array still has A/B storage. Preserve the cast semantics by clearing every value
            // bit whose X/Z bit is set.
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* const valuep = getFourstateExpressionArraySelHandler(
                nodep, getFourstateExpressionValue(nodep->fromp(), false));
            AstNodeExpr* const xzp = getFourstateExpressionArraySelHandler(
                nodep, getFourstateExpressionXZ(nodep->fromp(), false));
            AstAnd* const castp = new AstAnd{flp, valuep, new AstNot{flp, xzp}};
            setTwostate(castp);
            setTwostate(castp->rhsp());
            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            pushDeletep(nodep);
            relinker.relink(castp);
            FourstateLogicTypePropagator{castp};
            iterate(castp);
            return;
        }
        if (!isFourstate(nodep->bitp())) {
            iterateChildren(nodep);
            return;
        }

        // Dynamic lvalues are guarded by visit(AstNodeAssign).  A read from a two-state fixed
        // array with an X/Z index instead yields the element type's default value (zero), just as
        // V3Unknown does for an out-of-range two-state index.
        const AstNode* const basep = AstArraySel::baseFromp(nodep, true);
        if (const AstNodeVarRef* const varRefp = VN_CAST(basep, NodeVarRef)) {
            if (varRefp->access().isWriteOrRW()) {
                iterateChildren(nodep);
                return;
            }
        }

        AstNodeExpr* const newp
            = getFourstateExpressionArraySelHandler(nodep, nodep->fromp()->cloneTree(false), true);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
        FourstateLogicTypePropagator{newp};
        iterate(newp);
    }
    void visit(AstDelay* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        // A delay used as an assignment timing control is an operand, not a standalone
        // statement.  Keep the containing assignment as the insertion point so helper
        // statements produced while lowering a four-state delay expression become siblings of
        // the assignment.  Attaching them next to the AstDelay would turn the single op3 timing
        // control into an invalid list and later leave references to deleted helper variables.
        const AstNodeAssign* const assignp = VN_CAST(nodep->backp(), NodeAssign);
        if (!assignp || assignp->timingControlp() != nodep) m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const oldp = nodep->lhsp()->unlinkFrBack();
            pushDeletep(oldp);
            nodep->lhsp(getTwoStateCast(oldp));
        }
        if (nodep->rhsp() && isFourstate(nodep->rhsp())) {
            AstNodeExpr* const oldp = nodep->rhsp()->unlinkFrBack();
            pushDeletep(oldp);
            nodep->rhsp(getTwoStateCast(oldp));
        }
        if (nodep->throughoutp() && isFourstate(nodep->throughoutp())) {
            AstNodeExpr* const oldp = nodep->throughoutp()->unlinkFrBack();
            pushDeletep(oldp);
            nodep->throughoutp(getTruthExpr(oldp));
        }
        iterateChildren(nodep);
    }
    void visit(AstCoverToggle* const nodep) override {
        if (!isFourstate(nodep->origp())) {
            // Constant folding can make the sampled expression two-state after coverage created
            // its logic-typed history variable.  That history can only receive the sampled
            // two-state value, so retain only its value plane.
            if (isFourstate(nodep->changep())) {
                AstNodeExpr* const oldp = nodep->changep()->unlinkFrBack();
                nodep->changep(getFourstateExpressionValue(oldp, false));
                pushDeletep(oldp);
            }
            iterateChildren(nodep);
            return;
        }

        // Keep both planes in one toggle so a change to both bits of the A/B encoding counts
        // only once for the original SystemVerilog bit.
        AstNodeExpr* const valueOrigp = getFourstateExpressionValue(nodep->origp());
        AstNodeExpr* const xzOrigp = getFourstateExpressionXZ(nodep->origp());
        AstNodeExpr* const valueChangep = getFourstateExpressionValue(nodep->changep());
        AstNodeExpr* const xzChangep = getFourstateExpressionXZ(nodep->changep());
        pushDeletep(nodep->origp()->unlinkFrBack());
        pushDeletep(nodep->changep()->unlinkFrBack());
        nodep->origp(new AstFourstateExpr{nodep->fileline(), valueOrigp, xzOrigp});
        nodep->changep(new AstFourstateExpr{nodep->fileline(), valueChangep, xzChangep});
        iterateChildren(nodep);
    }
    void visit(AstLoopTest* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};
        if (isFourstate(nodep->condp())) {
            AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
            pushDeletep(condp);
            nodep->condp(getTruthExpr(condp));
        }
        iterateChildren(nodep);
    }
    void visit(AstNodeIf* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        if (isFourstate(nodep->condp())) {
            AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
            pushDeletep(condp);
            nodep->condp(getTruthExpr(condp));
        }
        {
            TmpVarsReleaser tmpVarsReleaser{*this};
            iterateAndNextNull(nodep->condp());
        }
        iterateAndNextNull(nodep->thensp());
        iterateAndNextNull(nodep->elsesp());
    }
    void visit(AstInside* const nodep) override {
        AstNodeExpr* resultp = nullptr;
        for (AstNodeExpr* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), NodeExpr)) {
            AstNodeExpr* const matchp = [&]() {
                if (AstInsideRange* const rangep = VN_CAST(itemp, InsideRange)) {
                    return rangep->newAndFromInside(nodep->exprp()->cloneTree(false),
                                                    rangep->lhsp()->cloneTree(false),
                                                    rangep->rhsp()->cloneTree(false));
                }
                return static_cast<AstNodeExpr*>(new AstEqWild{
                    itemp->fileline(), nodep->exprp()->cloneTree(false), itemp->cloneTree(false)});
            }();
            resultp
                = resultp
                      ? static_cast<AstNodeExpr*>(new AstLogOr{nodep->fileline(), resultp, matchp})
                      : matchp;
        }
        UASSERT_OBJ(resultp, nodep, "Inside expression has no membership items");
        FourstateLogicTypePropagator{resultp};
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(resultp);
        iterate(resultp);
    }
    void visit(AstCase* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        const bool needsLowering
            = isFourstate(nodep->exprp()) || hasFourstateInSubtree(nodep->exprp())
              || nodep->exprp()->exists(
                  [](const AstConst* const constp) { return constp->num().isAnyXZ(); })
              || nodep->exists([](const AstCaseItem* const itemp) {
                     for (AstNodeExpr* condp = itemp->condsp(); condp;
                          condp = VN_CAST(condp->nextp(), NodeExpr)) {
                         if (isFourstate(condp) || hasFourstateInSubtree(condp)
                             || condp->exists([](const AstConst* const constp) {
                                    return constp->num().isAnyXZ();
                                })) {
                             return true;
                         }
                     }
                     return false;
                 });
        if (!needsLowering || nodep->fourStateLowered()) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(!nodep->caseMatches(), nodep,
                    "case matches should be rejected before four-state lowering");
        AstNodeExpr* const selectorp = nodep->exprp();
        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            for (AstNodeExpr* condp = itemp->condsp(); condp;) {
                AstNodeExpr* const nextp = VN_AS(condp->nextp(), NodeExpr);
                AstExprStmt* const holderp = VN_CAST(condp, ExprStmt);
                AstNodeExpr* const valuep = holderp ? holderp->resultp() : condp;
                AstNodeExpr* matchp;
                AstNode* precalculationsp = holderp && holderp->stmtsp()
                                                ? holderp->stmtsp()->unlinkFrBackWithNext()
                                                : nullptr;
                {
                    // A case item is evaluated lazily in source order.  Keep all A/B helper
                    // calculations at this expression position; inserting them before the case
                    // would execute side effects from items that an earlier match should skip.
                    VL_RESTORER(m_expressionPrecalculationpp);
                    m_expressionPrecalculationpp = &precalculationsp;
                    if (nodep->caseInside() || VN_IS(valuep, InsideRange)) {
                        matchp = getInsideMatch(selectorp, valuep);
                    } else if (nodep->casex() || nodep->casez()) {
                        matchp = getWildcardCaseEquality(selectorp, valuep, nodep->casex());
                    } else {
                        matchp = getCaseEquality(selectorp, valuep);
                    }
                    // The comparison builders can contain nested four-state operands whose
                    // lowering creates additional temporaries (for example an impure index under
                    // $onehot).  Lower them while the item-local capture is still active.  The
                    // temporary holder supplies a parent link for replacements during traversal.
                    AstExprStmt* const loweringHolderp
                        = new AstExprStmt{condp->fileline(), nullptr, matchp};
                    FourstateLogicTypePropagator{loweringHolderp};
                    iterate(loweringHolderp->resultp());
                    matchp = loweringHolderp->resultp()->unlinkFrBack();
                    loweringHolderp->deleteTree();
                }
                AstNodeExpr* newp = new AstCCast{condp->fileline(), matchp, 1};
                if (precalculationsp) {
                    newp = new AstExprStmt{condp->fileline(), precalculationsp, newp};
                }
                condp->replaceWith(newp);
                pushDeletep(condp);
                condp = nextp;
            }
        }
        AstCaseItem* const itemsp
            = nodep->itemsp() ? nodep->itemsp()->unlinkFrBackWithNext() : nullptr;
        AstNode* const notParallelp
            = nodep->notParallelp() ? nodep->notParallelp()->unlinkFrBackWithNext() : nullptr;
        selectorp->unlinkFrBack();
        AstCase* const newp
            = new AstCase{nodep->fileline(), VCaseType::CT_CASE,
                          new AstConst{nodep->fileline(), AstConst::BitTrue{}}, itemsp};
        newp->addNotParallelp(notParallelp);
        newp->fullPragma(nodep->fullPragma());
        newp->parallelPragma(nodep->parallelPragma());
        newp->uniquePragma(nodep->uniquePragma());
        newp->unique0Pragma(nodep->unique0Pragma());
        newp->priorityPragma(nodep->priorityPragma());
        newp->fourStateLowered(true);
        nodep->replaceWith(newp);
        pushDeletep(selectorp);
        pushDeletep(nodep);
        FourstateLogicTypePropagator{newp};
        if (m_currentTmpSpotp == nodep) m_currentTmpSpotp = newp;
        // Child lowering can add helper statements before the rewritten case. Keep the insertion
        // point on the linked replacement rather than the detached source case.
        m_currentStmtp = newp;
        iterateChildren(newp);
    }
    void visit(AstCaseItem* const nodep) override { iterateChildren(nodep); }
    void visit(AstWait* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};

        // Virtual-interface dereferences can arrive wrapped in a freshly synthesized
        // AstExprStmt whose four-state propagation state was not retained.  Seed the wrapper
        // before querying it below.
        if (getLogicType(nodep->condp()) == UNINITIALIZED) {
            FourstateLogicTypePropagator{nodep->condp()};
        }
        AstNode* precalculationsp = nullptr;
        {
            VL_RESTORER(m_expressionPrecalculationpp);
            m_expressionPrecalculationpp = &precalculationsp;
            if (isFourstate(nodep->condp())) {
                AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
                pushDeletep(condp);
                nodep->condp(getTruthExpr(condp));
            } else {
                iterate(nodep->condp());
            }
        }
        if (precalculationsp) {
            AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
            nodep->condp(new AstExprStmt{nodep->fileline(), precalculationsp, condp});
            FourstateLogicTypePropagator{nodep->condp()};
        }
        iterateAndNextNull(nodep->stmtsp());
    }
    void visit(AstSenItem* const nodep) override {
        // Timing lowering can wrap a virtual-interface sensitivity expression in AstExprStmt
        // after the initial whole-tree propagation.  Classify that synthesized wrapper before
        // deciding whether its sensitivity needs A/B-plane lowering.
        if (getLogicType(nodep->sensp()) == UNINITIALIZED) {
            FourstateLogicTypePropagator{nodep->sensp()};
        }
        AstNode* precalculationsp = nullptr;
        {
            VL_RESTORER(m_expressionPrecalculationpp);
            m_expressionPrecalculationpp = &precalculationsp;
            if (!VN_IS(nodep->sensp(), FourstateExpr) && isFourstate(nodep->sensp())) {
                AstNodeExpr* const sensp = nodep->sensp()->unlinkFrBack();
                pushDeletep(sensp);
                nodep->sensp(new AstFourstateExpr{nodep->fileline(),
                                                  getFourstateExpressionValue(sensp),
                                                  getFourstateExpressionXZ(sensp)});
            } else {
                iterate(nodep->sensp());
            }
        }
        if (precalculationsp) {
            if (AstFourstateExpr* const fourstatep = VN_CAST(nodep->sensp(), FourstateExpr)) {
                if (nodep->edgeType() == VEdgeType::ET_CHANGED
                    || nodep->edgeType() == VEdgeType::ET_BOTHEDGE
                    || nodep->edgeType() == VEdgeType::ET_POSEDGE
                    || nodep->edgeType() == VEdgeType::ET_NEGEDGE) {
                    FileLine* const flp = nodep->fileline();
                    AstNodeExpr* const valuep = fourstatep->valuep()->unlinkFrBack();
                    AstNodeExpr* const xzp = fourstatep->xzp()->unlinkFrBack();
                    AstNodeExpr* const knownOnep = new AstAnd{
                        flp, new AstSel{flp, valuep->cloneTree(false), 0, 1},
                        new AstNot{flp, new AstSel{flp, xzp->cloneTree(false), 0, 1}}};
                    AstNodeExpr* const knownZerop = new AstAnd{
                        flp, new AstNot{flp, new AstSel{flp, valuep->cloneTree(false), 0, 1}},
                        new AstNot{flp, new AstSel{flp, xzp->cloneTree(false), 0, 1}}};
                    AstNodeExpr* const signaturep = new AstConcat{
                        flp, xzp,
                        new AstConcat{flp, valuep, new AstConcat{flp, knownOnep, knownZerop}}};
                    fourstatep->unlinkFrBack();
                    pushDeletep(fourstatep);
                    nodep->sensp(new AstExprStmt{flp, precalculationsp, signaturep});
                    nodep->fourStateEdge(true);
                } else {
                    AstNodeExpr* const valuep = fourstatep->valuep()->unlinkFrBack();
                    fourstatep->valuep(
                        new AstExprStmt{nodep->fileline(), precalculationsp, valuep});
                }
            } else {
                AstNodeExpr* const sensp = nodep->sensp()->unlinkFrBack();
                nodep->sensp(new AstExprStmt{nodep->fileline(), precalculationsp, sensp});
            }
        }
        const auto containsCall = [](AstNodeExpr* const exprp) {
            return exprp->exists([](AstNodeFTaskRef*) { return true; });
        };
        if (AstFourstateExpr* const fourstatep = VN_CAST(nodep->sensp(), FourstateExpr)) {
            if (!VN_IS(fourstatep->valuep(), ExprStmt) && containsCall(fourstatep->valuep())) {
                AstNodeExpr* const valuep = fourstatep->valuep()->unlinkFrBack();
                fourstatep->valuep(new AstExprStmt{nodep->fileline(), nullptr, valuep});
            }
            if (!VN_IS(fourstatep->xzp(), ExprStmt) && containsCall(fourstatep->xzp())) {
                AstNodeExpr* const xzp = fourstatep->xzp()->unlinkFrBack();
                fourstatep->xzp(new AstExprStmt{nodep->fileline(), nullptr, xzp});
            }
        } else if (!VN_IS(nodep->sensp(), ExprStmt) && containsCall(nodep->sensp())) {
            // V3Task normally rejects an impure function directly in a sensitivity expression,
            // as there is no statement insertion point for inlining it. AstExprStmt supplies that
            // local evaluation context without hoisting the call out of the repeatedly evaluated
            // sensitivity expression.
            AstNodeExpr* const sensp = nodep->sensp()->unlinkFrBack();
            nodep->sensp(new AstExprStmt{nodep->fileline(), nullptr, sensp});
        }

        if (AstNodeExpr* const oldCondp = nodep->condp()) {
            AstNode* condPrecalculationsp = nullptr;
            {
                VL_RESTORER(m_expressionPrecalculationpp);
                m_expressionPrecalculationpp = &condPrecalculationsp;
                if (isFourstate(oldCondp)) {
                    AstNodeExpr* const condp = oldCondp->unlinkFrBack();
                    pushDeletep(condp);
                    nodep->condp(getTruthExpr(condp));
                } else {
                    iterate(oldCondp);
                }
            }
            if (condPrecalculationsp) {
                AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
                nodep->condp(new AstExprStmt{nodep->fileline(), condPrecalculationsp, condp});
            }
        }
    }
    void visit(AstDisplay* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        if (nodep->filep() && isFourstate(nodep->filep())) {
            castFourstateWarn(nodep->filep());
            AstNodeExpr* const newp = getTwoStateCast(nodep->filep());
            pushDeletep(nodep->filep()->unlinkFrBack());
            nodep->filep(newp);
        }
        iterateChildren(nodep);
    }
    void visit(AstFClose* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        if (isFourstate(nodep->filep())) {
            castFourstateWarn(nodep->filep());
            AstNodeExpr* const newp = getTwoStateCast(nodep->filep());
            pushDeletep(nodep->filep()->unlinkFrBack());
            nodep->filep(newp);
        }
        iterateChildren(nodep);
    }
    void visit(AstFFlush* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        if (nodep->filep() && isFourstate(nodep->filep())) {
            castFourstateWarn(nodep->filep());
            AstNodeExpr* const newp = getTwoStateCast(nodep->filep());
            pushDeletep(nodep->filep()->unlinkFrBack());
            nodep->filep(newp);
        }
        iterateChildren(nodep);
    }
    void visit(AstNodeReadWriteMem* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};

        iterateAndNextNull(nodep->filenamep());
        iterateAndNextNull(nodep->lsbp());
        iterateAndNextNull(nodep->msbp());
        AstNodeExpr* const oldMemp = nodep->memp();
        if (!isFourstate(oldMemp)) {
            iterateAndNextNull(oldMemp);
            return;
        }
        if (!VN_IS(oldMemp->dtypep()->skipRefp(), UnpackArrayDType)) {
            oldMemp->v3warn(E_UNSUPPORTED, "Unsupported: Four-state "
                                               << nodep->verilogKwd()
                                               << " requires a fixed unpacked array");
            return;
        }
        AstNodeExpr* const valuep = getFourstateExpressionValue(oldMemp, false);
        AstNodeExpr* const xzp = getFourstateExpressionXZ(oldMemp, false);
        pushDeletep(oldMemp->unlinkFrBack());
        nodep->memp(new AstFourstateExpr{nodep->fileline(), valuep, xzp});
    }

    void cArgsHandler(AstNode* nodep) {
        for (; nodep; nodep = nodep->nextp()) {
            if (AstNodeExpr* const exprp = VN_CAST(nodep, NodeExpr)) {
                if (isFourstate(exprp)) {
                    castFourstateWarn(exprp);
                    AstNodeExpr* const newp = getTwoStateCast(exprp);
                    exprp->replaceWith(newp);
                    pushDeletep(exprp);
                    nodep = newp;
                }
            }
        }
    }

    void visit(AstCStmtUser* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        cArgsHandler(nodep->nodesp());
    }
    void visit(AstCExprUser* const nodep) override { cArgsHandler(nodep->nodesp()); }
    void visit(AstCExpr* const nodep) override { cArgsHandler(nodep->nodesp()); }
    void visit(AstCvtPackString* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const oldp = nodep->lhsp()->unlinkFrBack();
            nodep->lhsp(getTwoStateCast(oldp));
            pushDeletep(oldp);
        }
        iterateChildren(nodep);
    }
    void visit(AstCLog2* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const oldp = nodep->lhsp()->unlinkFrBack();
            nodep->lhsp(getTwoStateCast(oldp));
            pushDeletep(oldp);
        }
        iterateChildren(nodep);
    }
    void visit(AstSFormatF* const nodep) override {
        for (AstNodeExpr* exprp = nodep->exprsp(); exprp;
             exprp = VN_AS(exprp->nextp(), NodeExpr)) {
            // Constraint lowering builds nested formatting expressions for the SMT text. Some
            // of those nodes are created after the enclosing expression was first propagated,
            // so refresh each argument before deciding whether it needs an A/B conversion.
            FourstateLogicTypePropagator{exprp};
            if (isFourstate(exprp)) {
                if (AstSFormatArg* const sformatArgp = VN_CAST(exprp, SFormatArg)) {
                    const VFormatAttr oldAttr = sformatArgp->formatAttr();
                    if (!(oldAttr.isSigned() || oldAttr.isUnsigned())) {
                        castFourstateWarn(exprp);
                        AstNodeExpr* const currentExprp = sformatArgp->exprp();
                        currentExprp->replaceWith(getTwoStateCast(currentExprp));
                        pushDeletep(currentExprp);
                        setFourstate(exprp, false);
                        continue;
                    }
                    AstNodeExpr* const currentExprp = sformatArgp->exprp();
                    AstConcat* const packedp = new AstConcat{
                        currentExprp->fileline(), getFourstateExpressionXZ(currentExprp),
                        getFourstateExpressionValue(currentExprp)};
                    currentExprp->replaceWith(packedp);
                    sformatArgp->dtypeFrom(packedp);
                    sformatArgp->formatAttr(oldAttr.isSigned() ? VFormatAttr::FOURSTATE_SIGNED
                                                               : VFormatAttr::FOURSTATE_UNSIGNED);
                    pushDeletep(currentExprp);
                    FourstateLogicTypePropagator{sformatArgp};
                } else {
                    AstConcat* const packedp
                        = new AstConcat{exprp->fileline(), getFourstateExpressionXZ(exprp),
                                        getFourstateExpressionValue(exprp)};
                    AstSFormatArg* const newp = new AstSFormatArg{
                        exprp->fileline(), VFormatAttr::FOURSTATE_UNSIGNED, packedp};
                    exprp->replaceWith(newp);
                    pushDeletep(exprp);
                    exprp = newp;
                    FourstateLogicTypePropagator{newp};
                }
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstToStringN* const nodep) override {
        if (!isFourstate(nodep->lhsp())) {
            iterateChildren(nodep);
            return;
        }
        AstNodeExpr* const exprp = nodep->lhsp()->unlinkFrBack();
        AstNodeExpr* const replacementp = newFourstateToString(exprp);
        nodep->replaceWith(replacementp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterate(replacementp);
    }
    void visit(AstPin* const nodep) override {
        AstVar* const varp = nodep->modVarp();
        if (!(varp->fourstateComplementp() || varp->isFourstateComplement())) {
            if (AstNodeExpr* exprp = VN_CAST(nodep->exprp(), NodeExpr)) {
                if (!(VN_IS(exprp, NodeVarRef) || VN_IS(exprp, Const))) {
                    if (varp->direction() == VDirection::INPUT) {
                        if (needsSplitting(varp->dtypep())) {
                            // Materialize a general input expression as a four-state wire.  Its
                            // continuous assignment is lowered normally, which preserves one
                            // evaluation of impure function calls while exposing both A/B planes
                            // to the cell pins.
                            FileLine* const flp = exprp->fileline();
                            AstNodeExpr* const oldExprp = exprp->unlinkFrBack();
                            AstVar* const tmpp = new AstVar{flp, VVarType::WIRE, tmpName(exprp),
                                                            oldExprp->dtypep()};
                            AstAssignW* const assignp = new AstAssignW{
                                flp, new AstVarRef{flp, tmpp, VAccess::WRITE}, oldExprp};
                            AstAlways* const alwaysp = new AstAlways{assignp};
                            m_modp->addStmtsp(tmpp);
                            m_modp->addStmtsp(alwaysp);
                            nodep->exprp(new AstVarRef{flp, tmpp, VAccess::READ});
                            FourstateLogicTypePropagator{alwaysp};
                            FourstateLogicTypePropagator{nodep->exprp()};
                            iterate(alwaysp);
                            exprp = VN_AS(nodep->exprp(), NodeExpr);
                        }
                    } else if ((varp->direction() == VDirection::OUTPUT
                                || varp->direction() == VDirection::INOUT)
                               && simpleFourstatePinLvalue(exprp)) {
                        // A constant packed or unpacked selection remains a direct lvalue for an
                        // output/inout connection. Split that selection plane-for-plane below;
                        // materializing it as an input-style temporary would reverse its drive
                        // direction and lose updates from the child.
                    } else {
                        exprp->v3warn(
                            E_UNSUPPORTED,
                            "Unsupported: Cells with non-variable output/inout pins with "
                            "--fourstate");
                        return;
                    }
                }
                if (needsSplitting(varp->dtypep()) && !isFourstate(exprp) && !VN_IS(exprp, Const)
                    && varp->direction() == VDirection::OUTPUT) {
                    // A four-state output cannot connect its B plane to a constant when the
                    // actual is two-state: that makes the generated output pin an electrical
                    // short.  It also cannot connect only the A plane, as X is encoded as A=B=1
                    // and must convert to zero at a two-state boundary.  Receive both planes in
                    // a four-state temporary, then let ordinary assignment lowering perform the
                    // A&~B conversion into the two-state actual.
                    FileLine* const flp = exprp->fileline();
                    AstNodeExpr* const actualp = exprp->unlinkFrBack();
                    AstVar* const tmpp
                        = new AstVar{flp, VVarType::WIRE, tmpName(exprp), varp->dtypep()};
                    m_modp->addStmtsp(tmpp);
                    nodep->exprp(new AstVarRef{flp, tmpp, VAccess::WRITE});
                    AstAssignW* const copyOutp
                        = new AstAssignW{flp, actualp, new AstVarRef{flp, tmpp, VAccess::READ}};
                    V3LinkLValue::linkLValueSet(copyOutp->lhsp(), true);
                    AstAlways* const alwaysp = new AstAlways{copyOutp};
                    m_modp->addStmtsp(alwaysp);
                    FourstateLogicTypePropagator{alwaysp};
                    iterate(alwaysp);
                    exprp = VN_AS(nodep->exprp(), NodeExpr);
                    FourstateLogicTypePropagator{exprp};
                }
                if (needsSplitting(varp->dtypep())) {
                    AstPin* const newp = new AstPin{
                        nodep->fileline(), nodep->pinNum(),
                        nodep->name().empty() ? "" : nodep->name() + FOURSTATE_XZ_SUFFIX,
                        getFourstateExpressionXZ(exprp)};
                    nodep->addNextHere(newp);
                    AstNodeExpr* const oldp = exprp->unlinkFrBack();
                    pushDeletep(oldp);
                    nodep->exprp(getFourstateExpressionValue(oldp));
                    splitVar(varp);  // Ensure that variable is splitted
                    nodep->modVarp(getSplittedValue(varp));
                    newp->modVarp(getSplittedXZ(varp));
                } else if (isFourstate(exprp)) {
                    switch (varp->direction()) {
                    case VDirection::INPUT: {
                        pushDeletep(exprp->unlinkFrBack());
                        nodep->exprp(getTwoStateCast(exprp));
                    } break;
                    case VDirection::OUTPUT: {
                        if (simpleFourstateLvalueVarp(exprp)) {
                            AstNodeExpr* const oldp = exprp->unlinkFrBack();
                            FileLine* const flp = oldp->fileline();
                            const string baseName = tmpName(oldp);
                            AstVar* const valueTmpp
                                = new AstVar{flp, VVarType::WIRE, baseName + "__Vvalue",
                                             twoStatePlaneDType(oldp->dtypep())};
                            AstVar* const xzTmpp
                                = new AstVar{flp, VVarType::WIRE, baseName + "__Vxz",
                                             twoStatePlaneDType(oldp->dtypep())};
                            valueTmpp->fourstateComplementp(xzTmpp);
                            valueTmpp->noSubst(true);
                            xzTmpp->noSubst(true);
                            m_modp->addStmtsp(valueTmpp);
                            m_modp->addStmtsp(xzTmpp);

                            // The two-state child drives A while B is known zero. Route both
                            // planes through a paired temporary so V3Inst's later A assignment
                            // and this B assignment remain one electrical driver when scoped
                            // wired-net resolution runs.
                            AstAssignW* const valueOutp = new AstAssignW{
                                flp, getFourstateExpressionValue(oldp),
                                new AstVarRef{flp, valueTmpp, VAccess::READ}};
                            AstAssignW* const xzOutp = new AstAssignW{
                                flp, getFourstateExpressionXZ(oldp),
                                new AstVarRef{flp, xzTmpp, VAccess::READ}};
                            AstAssignW* const xzZerop
                                = new AstAssignW{flp,
                                                 new AstVarRef{flp, xzTmpp, VAccess::WRITE},
                                                 createZeroOrOnesp(oldp)};
                            AstAlways* const valueAlwaysp = new AstAlways{valueOutp};
                            AstAlways* const xzAlwaysp = new AstAlways{xzOutp};
                            AstAlways* const zeroAlwaysp = new AstAlways{xzZerop};
                            m_modp->addStmtsp(valueAlwaysp);
                            m_modp->addStmtsp(xzAlwaysp);
                            m_modp->addStmtsp(zeroAlwaysp);
                            FourstateLogicTypePropagator{valueAlwaysp};
                            FourstateLogicTypePropagator{xzAlwaysp};
                            FourstateLogicTypePropagator{zeroAlwaysp};
                            nodep->exprp(
                                new AstVarRef{flp, valueTmpp, VAccess::WRITE});
                            pushDeletep(oldp);
                        } else {
                            exprp->v3warn(E_UNSUPPORTED, "Unsupported: Four-state non variable "
                                                         "reference output pin with --fourstate");
                            return;
                        }
                    } break;
                    default:
                        nodep->v3fatalSrc(
                            "Unexpected four-state pin direction: " << varp->direction().ascii());
                        break;
                    }
                }
            } else if (!nodep->exprp() && needsSplitting(varp->dtypep())) {
                AstPin* const newp = new AstPin{
                    nodep->fileline(), nodep->pinNum(),
                    nodep->name().empty() ? "" : nodep->name() + FOURSTATE_XZ_SUFFIX, nullptr};
                nodep->addNextHere(newp);
                splitVar(varp);  // Ensure that variable is splitted
                nodep->modVarp(getSplittedValue(varp));
                newp->modVarp(getSplittedXZ(varp));
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstNodeFTaskRef* const nodep) override {
        if (!isFTaskRefHandled(nodep)) {
            setFTaskRefHandled(nodep);
            size_t currentArgIdx = 0;
            const FTaskPortsHelper& fTaskPortsHelper = getFTaskPortHelper(nodep->taskp());
            for (AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
                AstVar* const varp = fTaskPortsHelper.getArgPortVar(argp->name(), currentArgIdx);
                ++currentArgIdx;
                const bool copiesOut = varp->direction() == VDirection::OUTPUT
                                       || varp->direction() == VDirection::INOUT;
                if (copiesOut
                    && (VN_IS(argp->exprp(), Sel) || VN_IS(argp->exprp(), ArraySel))) {
                    // Keep a dynamic packed or unpacked output selection as an lvalue.  Lowering
                    // it as an ordinary read would make a conditional rvalue, which V3Task
                    // cannot use for its copy-out assignment.  The explicit temporary also lets
                    // the normal assignment lowering guard an X/Z or out-of-range copy-out
                    // without suppressing the function or task call itself.
                    FileLine* const flp = argp->fileline();
                    AstNodeExpr* const actualp = argp->exprp()->unlinkFrBack();
                    AstVar* const tmpp = needsSplitting(varp->dtypep()) ? createTypedTmp(actualp)
                                                                        : createTmp(varp);
                    if (varp->direction() == VDirection::INOUT) {
                        AstAssign* const copyInp
                            = new AstAssign{flp, new AstVarRef{flp, tmpp, VAccess::WRITE},
                                            actualp->cloneTree(false)};
                        // The clone came from a writable actual and therefore retained WRITE/RW
                        // access flags.  It is a read in the inout copy-in; correcting the flags
                        // lets dynamic-select lowering apply its X/Z and bounds checks.
                        V3LinkLValue::linkLValueSet(copyInp->rhsp(), false);
                        addPrecalculation(copyInp);
                        iterate(copyInp);
                    }
                    argp->exprp(new AstVarRef{flp, tmpp, VAccess::WRITE});
                    FourstateLogicTypePropagator{argp->exprp()};
                    AstAssign* const copyOutp
                        = new AstAssign{flp, actualp, new AstVarRef{flp, tmpp, VAccess::READ}};
                    FourstateLogicTypePropagator{copyOutp};
                    UASSERT_OBJ(m_currentStmtp, nodep,
                                "Output argument requires a containing statement");
                    m_currentStmtp->addNextHere(copyOutp);
                    iterate(copyOutp);
                    if (!needsSplitting(varp->dtypep())) continue;
                }
                if (copiesOut) { markOutputLvalueSels(argp->exprp()); }
                if (needsSplitting(varp->dtypep())) {
                    AstNodeExpr* xzp = nullptr;
                    if (!isFourstate(argp->exprp()) && varp->direction().isWritable()) {
                        AstVar* const discardp = createTmp(varp);
                        AstVarRef* const discardWritep
                            = new AstVarRef{argp->fileline(), discardp, VAccess::WRITE};
                        addPrecalculation(new AstAssign{argp->fileline(), discardWritep,
                                                        createZeroOrOnesp(discardWritep)});
                        xzp = new AstVarRef{argp->fileline(), discardp, VAccess::READWRITE};
                    } else {
                        xzp = getFourstateExpressionXZ(argp->exprp());
                    }
                    AstArg* const newp = new AstArg{
                        argp->fileline(),
                        argp->name().empty() ? "" : (varp->name() + FOURSTATE_XZ_SUFFIX), xzp};
                    argp->addNextHere(newp);
                    AstNodeExpr* const oldp = argp->exprp()->unlinkFrBack();
                    pushDeletep(oldp);
                    argp->exprp(getFourstateExpressionValue(oldp));
                    if (!argp->name().empty()) argp->name(argp->name() + FOURSTATE_VALUE_SUFFIX);
                    argp = VN_AS(argp->nextp(), Arg);
                } else if (isFourstate(argp->exprp())) {
                    AstNodeExpr* const oldp = argp->exprp()->unlinkFrBack();
                    if (varp->direction() == VDirection::INOUT) {
                        // Inout is value-result: copy a four-state actual into the two-state
                        // formal using the normal A&~B conversion, then copy the known result
                        // back to the original lvalue.  Passing the A plane directly would turn
                        // X (A=1, B=1) into 1 instead of 0.
                        FileLine* const flp = argp->fileline();
                        AstNodeExpr* const outputActualp = oldp->cloneTree(false);
                        AstVar* const tmpp = createTmp(varp);
                        AstAssign* const copyInp = new AstAssign{
                            flp, new AstVarRef{flp, tmpp, VAccess::WRITE}, getTwoStateCast(oldp)};
                        addPrecalculation(copyInp);
                        argp->exprp(new AstVarRef{flp, tmpp, VAccess::READWRITE});
                        AstAssign* const copyOutp = new AstAssign{
                            flp, outputActualp, new AstVarRef{flp, tmpp, VAccess::READ}};
                        FourstateLogicTypePropagator{copyOutp};
                        UASSERT_OBJ(m_currentStmtp, nodep,
                                    "Inout argument requires a containing statement");
                        m_currentStmtp->addNextHere(copyOutp);
                        iterate(copyOutp);
                        pushDeletep(oldp);
                    } else if (varp->direction() == VDirection::OUTPUT) {
                        // A two-state output writes the value plane of a four-state actual and
                        // clears its X/Z plane on copy-out.  A two-state cast is an rvalue and
                        // therefore cannot be passed as an output argument.
                        AstNodeExpr* const valuep = getFourstateExpressionValue(oldp);
                        AstNodeExpr* const xzp = getFourstateExpressionXZ(oldp);
                        argp->exprp(valuep);
                        AstAssign* const clearp
                            = new AstAssign{argp->fileline(), xzp, createZeroOrOnesp(oldp)};
                        FourstateLogicTypePropagator{clearp};
                        UASSERT_OBJ(m_currentStmtp, nodep,
                                    "Output argument requires a containing statement");
                        m_currentStmtp->addNextHere(clearp);
                        pushDeletep(oldp);
                    } else {
                        argp->exprp(getTwoStateCast(oldp));
                        pushDeletep(oldp);
                    }
                }
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstCastWrap* const nodep) override {
        if (!isFourstate(nodep) && isFourstate(nodep->lhsp())) {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            pushDeletep(lhsp);
            nodep->lhsp(nodep->fourstateRawValue() ? getFourstateExpressionValue(lhsp, false)
                                                   : getTwoStateCast(lhsp));
        }
        iterateChildren(nodep);
    }
    void visit(AstBitsToRealD* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            pushDeletep(lhsp);
            nodep->lhsp(getTwoStateCast(lhsp));
        }
        iterateChildren(nodep);
    }
    void visit(AstIToRD* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            pushDeletep(lhsp);
            nodep->lhsp(getTwoStateCast(lhsp));
        }
        iterateChildren(nodep);
    }
    void visit(AstISToRD* const nodep) override {
        if (isFourstate(nodep->lhsp())) {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            pushDeletep(lhsp);
            nodep->lhsp(getTwoStateCast(lhsp));
        }
        iterateChildren(nodep);
    }
    void replaceTwoStateExpr(AstNodeExpr* const oldp, AstNodeExpr* const newp) {
        newp->dtypeFrom(oldp);
        FourstateLogicTypePropagator{newp};
        VNRelinker relinker;
        oldp->unlinkFrBack(&relinker);
        pushDeletep(oldp);
        relinker.relink(newp);
    }
    AstNodeExpr* getKnownOneBits(AstNodeExpr* const exprp) {
        FileLine* const flp = exprp->fileline();
        return new AstAnd{flp, getFourstateExpressionValue(exprp),
                          new AstNot{flp, getFourstateExpressionXZ(exprp)}};
    }
    void visit(AstIsUnknown* const nodep) override {
        if (!hasFourstateInSubtree(nodep) && !isFourstate(nodep->lhsp())) {
            iterateChildren(nodep);
            return;
        }
        replaceTwoStateExpr(
            nodep, new AstRedOr{nodep->fileline(), getFourstateExpressionXZ(nodep->lhsp())});
    }
    void visit(AstCountOnes* const nodep) override {
        if (!hasFourstateInSubtree(nodep) && !isFourstate(nodep->lhsp())) {
            iterateChildren(nodep);
            return;
        }
        replaceTwoStateExpr(nodep,
                            new AstCountOnes{nodep->fileline(), getKnownOneBits(nodep->lhsp())});
    }
    void visit(AstOneHot* const nodep) override {
        if (!hasFourstateInSubtree(nodep) && !isFourstate(nodep->lhsp())) {
            iterateChildren(nodep);
            return;
        }
        replaceTwoStateExpr(nodep,
                            new AstOneHot{nodep->fileline(), getKnownOneBits(nodep->lhsp())});
    }
    void visit(AstOneHot0* const nodep) override {
        if (!hasFourstateInSubtree(nodep) && !isFourstate(nodep->lhsp())) {
            iterateChildren(nodep);
            return;
        }
        replaceTwoStateExpr(nodep,
                            new AstOneHot0{nodep->fileline(), getKnownOneBits(nodep->lhsp())});
    }
    void visit(AstCountBits* const nodep) override {
        if (!hasFourstateInSubtree(nodep)) {
            iterateChildren(nodep);
            return;
        }
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* selectedp = nullptr;
        for (uint8_t i = 0; i < nodep->controlCount(); ++i) {
            AstNodeExpr* const controlp = nodep->controlp(i);
            AstNodeExpr* const repeatedValuep
                = new AstReplicate{flp, getFourstateExpressionValue(controlp),
                                   static_cast<uint32_t>(nodep->lhsp()->width())};
            AstNodeExpr* const repeatedXzp
                = new AstReplicate{flp, getFourstateExpressionXZ(controlp),
                                   static_cast<uint32_t>(nodep->lhsp()->width())};
            AstNodeExpr* const matchesp = new AstAnd{
                flp,
                new AstNot{flp, new AstXor{flp, getFourstateExpressionValue(nodep->lhsp()),
                                           repeatedValuep}},
                new AstNot{flp,
                           new AstXor{flp, getFourstateExpressionXZ(nodep->lhsp()), repeatedXzp}}};
            selectedp = selectedp ? static_cast<AstNodeExpr*>(new AstOr{flp, selectedp, matchesp})
                                  : matchesp;
        }
        UASSERT_OBJ(selectedp, nodep, "$countbits requires at least one control expression");
        replaceTwoStateExpr(nodep, new AstCountOnes{flp, selectedp});
    }
    void visit(AstEqCase* const nodep) override {
        AstNodeExpr* const newp = getCaseEquality(nodep->lhsp(), nodep->rhsp());
        { FourstateLogicTypePropagator{newp}; }
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
    }
    void visit(AstNeqCase* const nodep) override {
        AstNodeExpr* const newp
            = new AstLogNot{nodep->fileline(), getCaseEquality(nodep->lhsp(), nodep->rhsp())};
        { FourstateLogicTypePropagator{newp}; }
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
    }
    void visit(AstSel* const nodep) override {
        UASSERT_OBJ(!isFourstate(nodep), nodep,
                    "This visitor shall never be reached for four-state AstSel");
        if (!isSelpHandled(nodep)) {
            setSelpHandled(nodep);
            // A two-state slice can still be selected from a four-state packed aggregate.  Read
            // that slice from the aggregate's value plane; cloning the unsplit aggregate leaves
            // an unhandled four-state VarRef below the otherwise two-state AstSel.
            AstNodeExpr* const fromp = isFourstate(nodep->fromp())
                                           ? getFourstateExpressionValue(nodep->fromp(), false)
                                           : nodep->fromp()->cloneTree(false);
            AstNodeExpr* const newp = getFourstateExpressionSelHandler(nodep, fromp, true);
            { FourstateLogicTypePropagator{newp}; }
            // This visitor is only reached for a two-state selection.  A full-width selection
            // may fold to its ArraySel child, whose context-derived dtype can still be logic;
            // retain the selection's known two-state semantics on that replacement root.
            setTwostate(newp);
            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            pushDeletep(nodep);
            relinker.relink(newp);
        } else {
            iterateChildren(nodep);
        }
    }
    void visit(AstSFormat* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        m_currentStmtp = nodep;
        TmpVarsReleaser tmpVarsReleaser{*this};
        AstNodeExpr* const oldLhsp = nodep->lhsp();
        if (isFourstate(oldLhsp)) {
            AstNodeExpr* const valueLhsp = getFourstateExpressionValue(oldLhsp);
            AstNodeExpr* const xzLhsp = getFourstateExpressionXZ(oldLhsp);
            AstAssign* const clearp
                = new AstAssign{nodep->fileline(), xzLhsp, createZeroOrOnesp(oldLhsp)};
            oldLhsp->unlinkFrBack();
            pushDeletep(oldLhsp);
            nodep->lhsp(valueLhsp);
            nodep->addNextHere(clearp);
        }
        iterateChildren(nodep);
    }
    template <typename T_ScanF>
    void scanFHandler(T_ScanF* const nodep) {
        UASSERT_OBJ(m_currentStmtp, nodep,
                    nodep->verilogKwd() << " requires a containing statement");
        TmpVarsReleaser tmpVarsReleaser{*this};
        bool hasFourstateOutput = false;
        for (AstNodeExpr* exprp = nodep->exprsp(); exprp;
             exprp = VN_CAST(exprp->nextp(), NodeExpr)) {
            hasFourstateOutput |= isFourstate(exprp);
        }
        if (!hasFourstateOutput) {
            iterateChildren(nodep);
            return;
        }

        FileLine* const flp = nodep->fileline();
        AstVar* const resultVarp = createTmp(nodep);
        AstNode* copyOutsp = nullptr;
        uint32_t outputIndex = 0;
        for (AstNodeExpr* exprp = nodep->exprsp(); exprp;) {
            AstNodeExpr* const nextp = VN_CAST(exprp->nextp(), NodeExpr);
            ++outputIndex;
            if (!isFourstate(exprp)) {
                exprp = nextp;
                continue;
            }

            AstVar* const outputVarp = createTypedTmp(exprp);
            splitVar(outputVarp);
            AstVar* const valueVarp = getSplittedValue(outputVarp);
            AstVar* const xzVarp = getSplittedXZ(outputVarp);
            AstFourstateExpr* const newp = new AstFourstateExpr{
                exprp->fileline(), new AstVarRef{flp, valueVarp, VAccess::WRITE},
                new AstVarRef{flp, xzVarp, VAccess::WRITE}};
            exprp->replaceWith(newp);

            AstAssign* const copyOutp
                = new AstAssign{flp, exprp, new AstVarRef{flp, outputVarp, VAccess::READ}};
            AstIf* const matchedp
                = new AstIf{flp,
                            new AstGte{flp, new AstVarRef{flp, resultVarp, VAccess::READ},
                                       new AstConst{flp, outputIndex}},
                            copyOutp};
            copyOutsp = AstNode::addNextNull(copyOutsp, matchedp);
            exprp = nextp;
        }

        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        AstAssign* const scanp
            = new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE}, nodep};
        scanp->addNextHere(copyOutsp);
        AstExprStmt* const replacementp
            = new AstExprStmt{flp, scanp, new AstVarRef{flp, resultVarp, VAccess::READ}};
        FourstateLogicTypePropagator{replacementp};
        relinker.relink(replacementp);
        iterate(replacementp);
    }
    void visit(AstFScanF* const nodep) override { scanFHandler(nodep); }
    void visit(AstSScanF* const nodep) override { scanFHandler(nodep); }
    void visit(AstLogOr* const nodep) override {
        if (!hasFourstateInSubtree(nodep->rhsp())) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(!isFourstate(nodep), nodep,
                    "This shall be reached only by two-state expressions");
        FileLine* const flp = nodep->fileline();
        AstVar* resultVarp = createTmp(nodep);
        addPrecalculation(new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                        new AstRedOr{flp, nodep->lhsp()->unlinkFrBack()}});
        addPrecalculation(
            new AstIf{flp, new AstNot{flp, new AstVarRef{flp, resultVarp, VAccess::READ}},
                      new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                    new AstRedOr{flp, nodep->rhsp()->unlinkFrBack()}}});
        AstVarRef* const newp = new AstVarRef{flp, resultVarp, VAccess::READ};
        setFourstate(newp, false);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
    }
    void visit(AstLogAnd* const nodep) override {
        if (!hasFourstateInSubtree(nodep->rhsp())) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(!isFourstate(nodep), nodep,
                    "This shall be reached only by two-state expressions");
        FileLine* const flp = nodep->fileline();
        AstVar* resultVarp = createTmp(nodep);
        addPrecalculation(new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                        new AstRedOr{flp, nodep->lhsp()->unlinkFrBack()}});
        addPrecalculation(
            new AstIf{flp, new AstVarRef{flp, resultVarp, VAccess::READ},
                      new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                    new AstRedOr{flp, nodep->rhsp()->unlinkFrBack()}}});
        AstVarRef* const newp = new AstVarRef{flp, resultVarp, VAccess::READ};
        setFourstate(newp, false);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
    }
    void visit(AstCond* const nodep) override {
        UASSERT_OBJ(!isFourstate(nodep), nodep,
                    "This shall be reached only by two-state expressions");
        if (isFourstate(nodep->condp())) {
            const AstNodeDType* const resultDTypep = nodep->dtypep()->skipRefp();
            const bool twostateFixedArray
                = VN_IS(resultDTypep, UnpackArrayDType) && !isFourstate(nodep->thenp())
                  && !isFourstate(nodep->elsep());
            if (resultDTypep->isDouble() || resultDTypep->isString()
                || VN_IS(resultDTypep, ClassRefDType) || twostateFixedArray) {
                // IEEE 1800-2023 11.4.11: An ambiguous condition with unequal nonintegral
                // alternatives produces the type's default value.  Evaluate both alternatives
                // exactly once before comparing them.
                FileLine* const flp = nodep->fileline();
                AstVar* const resultVarp = createTypedTmp(nodep);
                AstVar* const thenVarp = createTypedTmp(nodep->thenp());
                AstVar* const elseVarp = createTypedTmp(nodep->elsep());

                // Build both control-flow paths from pristine expressions.  Lowering the arms
                // first and then cloning them would duplicate already-rewritten four-state
                // function calls, including their hidden A/B return arguments.  The inserted
                // AstIf is visited normally after this expression and lowers each copy in its
                // own lazy branch.
                AstNodeExpr* const conditionp = nodep->condp()->unlinkFrBack();
                AstNodeExpr* const thenKnownp = nodep->thenp()->unlinkFrBack();
                AstNodeExpr* const elseKnownp = nodep->elsep()->unlinkFrBack();

                AstAssign* const saveThenp
                    = new AstAssign{flp, new AstVarRef{flp, thenVarp, VAccess::WRITE},
                                    thenKnownp->cloneTree(false)};
                AstAssign* const saveElsep
                    = new AstAssign{flp, new AstVarRef{flp, elseVarp, VAccess::WRITE},
                                    elseKnownp->cloneTree(false)};
                saveThenp->addNextHere(saveElsep);
                AstNodeExpr* equalp = nullptr;
                AstNodeExpr* defaultp = nullptr;
                if (resultDTypep->isDouble()) {
                    equalp = new AstEqD{flp, new AstVarRef{flp, thenVarp, VAccess::READ},
                                        new AstVarRef{flp, elseVarp, VAccess::READ}};
                    defaultp = new AstConst{flp, AstConst::RealDouble{}, 0.0};
                } else if (resultDTypep->isString()) {
                    equalp = new AstEqN{flp, new AstVarRef{flp, thenVarp, VAccess::READ},
                                        new AstVarRef{flp, elseVarp, VAccess::READ}};
                    defaultp = new AstConst{flp, AstConst::String{}, ""};
                } else if (twostateFixedArray) {
                    // VlUnpacked equality compares the complete aggregate. This work occurs only
                    // for an X/Z condition; known conditions retain a single array assignment.
                    equalp = new AstEq{flp, new AstVarRef{flp, thenVarp, VAccess::READ},
                                       new AstVarRef{flp, elseVarp, VAccess::READ}};
                    defaultp = new AstCReset{flp, resultVarp, false};
                } else {
                    equalp = new AstEq{flp, new AstVarRef{flp, thenVarp, VAccess::READ},
                                       new AstVarRef{flp, elseVarp, VAccess::READ}};
                    defaultp = new AstConst{flp, AstConst::Null{}};
                }
                saveElsep->addNextHere(
                    new AstIf{flp, equalp,
                              new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                            new AstVarRef{flp, thenVarp, VAccess::READ}},
                              new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                            defaultp}});

                AstIf* const knownCondp
                    = new AstIf{flp, getFourstateExpressionValue(conditionp),
                                new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                              thenKnownp},
                                new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                              elseKnownp}};
                addPrecalculation(
                    new AstIf{flp, getFourstateExpressionXZ(conditionp), saveThenp, knownCondp});
                pushDeletep(conditionp);

                AstVarRef* const newp = new AstVarRef{flp, resultVarp, VAccess::READ};
                setFourstate(newp, false);
                VNRelinker relinker;
                nodep->unlinkFrBack(&relinker);
                pushDeletep(nodep);
                relinker.relink(newp);
                return;
            }
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: Conditional expression with four-state "
                                         "condition and non-integral result with --fourstate");
            return;
        }
        if (!hasFourstateInSubtree(nodep->thenp()) && !hasFourstateInSubtree(nodep->elsep())) {
            iterateChildren(nodep);
            return;
        }
        FileLine* const flp = nodep->fileline();
        // The conditional itself is two-state here even though one of its arms contains a
        // four-state subtree.  Preserve non-integral result types, but use a bit temporary for
        // integral/packed results.  A typed `logic` temporary would be split again and the
        // replacement reference would incorrectly become four-state on the final propagation
        // pass (for example `phase ? value === X : value === Z`).
        AstVar* const resultVarp = nodep->dtypep()->skipRefp()->isIntegralOrPacked()
                                       ? createTmp(nodep)
                                       : createTypedTmp(nodep);
        addPrecalculation(
            new AstIf{flp, nodep->condp()->unlinkFrBack(),
                      new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                    nodep->thenp()->unlinkFrBack()},
                      new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE},
                                    nodep->elsep()->unlinkFrBack()}});
        AstVarRef* const newp = new AstVarRef{flp, resultVarp, VAccess::READ};
        setFourstate(newp, false);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        pushDeletep(nodep);
        relinker.relink(newp);
    }
    void visit(AstValuePlusArgs* const nodep) override {
        AstNodeExpr* const oldOutp = nodep->outp();
        if (!isFourstate(oldOutp)) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(m_currentStmtp, nodep, "$value$plusargs requires a containing statement");
        TmpVarsReleaser tmpVarsReleaser{*this};
        FileLine* const flp = nodep->fileline();
        AstVar* const outputVarp = createTypedTmp(oldOutp);
        splitVar(outputVarp);
        AstVar* const valueVarp = getSplittedValue(outputVarp);
        AstVar* const xzVarp = getSplittedXZ(outputVarp);

        oldOutp->unlinkFrBack();
        nodep->outp(new AstFourstateExpr{flp, new AstVarRef{flp, valueVarp, VAccess::WRITE},
                                         new AstVarRef{flp, xzVarp, VAccess::WRITE}});

        AstVar* const resultVarp = createTmp(nodep);
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        AstAssign* const callp
            = new AstAssign{flp, new AstVarRef{flp, resultVarp, VAccess::WRITE}, nodep};
        AstAssign* const copyOutp
            = new AstAssign{flp, oldOutp, new AstVarRef{flp, outputVarp, VAccess::READ}};
        callp->addNextHere(
            new AstIf{flp, new AstVarRef{flp, resultVarp, VAccess::READ}, copyOutp});
        AstExprStmt* const replacementp
            = new AstExprStmt{flp, callp, new AstVarRef{flp, resultVarp, VAccess::READ}};
        FourstateLogicTypePropagator{replacementp};
        relinker.relink(replacementp);
        iterate(replacementp);
    }

    // Skip these trees since these expressions are not supported anyway
    // LCOV_EXCL_START
    void visit(AstCvtPackedToArray* const) override {}
    void visit(AstTestPlusArgs* const) override {}
    void visit(AstFOpenMcd* const) override {}
    void visit(AstConsPackUOrStruct* const) override {}
    // LCOV_EXCL_STOP

    void visit(AstNodeProcedure* const nodep) override {
        // Independent processes must not share writable expression temporaries.
        VL_RESTORER_CLEAR(m_tmpUnusedVarps);
        iterateChildren(nodep);
    }
    void visit(AstFork* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        TmpVarsReleaser tmpVarsReleaser{*this};
        m_currentStmtp = nodep;
        iterateAndNextNull(nodep->declsp());
        iterateAndNextNull(nodep->stmtsp());
        for (AstBegin* branchp = nodep->forksp(); branchp;
             branchp = VN_AS(branchp->nextp(), Begin)) {
            // A child may outlive its parent or execute concurrently with another branch.
            VL_RESTORER_CLEAR(m_tmpUnusedVarps);
            iterate(branchp);
        }
    }
    void visit(AstNodeFTask* const nodep) override {
        VL_RESTORER(m_currentTmpSpotp);
        VL_RESTORER_CLEAR(m_tmpUnusedVarps);
        VL_RESTORER(m_tmpFuncLocal);
        VL_RESTORER(m_currentFTaskp);
        m_currentFTaskp = nodep;
        m_tmpFuncLocal = true;
        m_currentTmpSpotp = nodep->stmtsp();
        TmpVarsReleaser releaser{*this};
        // Make sure FTasks use only local variables - prevents using tmp
        // which may be used by a caller
        for (auto& it : m_tmpUnusedVarps) it.clear();
        iterateChildren(nodep);
    }
    void visit(AstVar* const nodep) override {
        if (VL_UNLIKELY(!isDTypepSupported(nodep->dtypep()->skipRefp()).first)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: Variable of type: " << nodep->dtypep()->prettyDTypeNameQ()
                                                            << " with --fourstate");
        } else if (needsSplitting(nodep->dtypep())) {
            splitVar(nodep);
        }
        iterateChildren(nodep);
    }
    void visit(AstPull* const nodep) override {
        FileLine* const flp = nodep->fileline();
        AstConst* const valuep = createZeroOrOnesp(nodep->lhsp(), nodep->direction());
        AstAssignW* const assignp = new AstAssignW{flp, nodep->lhsp()->unlinkFrBack(), valuep};
        AstNodeVarRef* const refp = AstNodeVarRef::varRefLValueRecurse(assignp->lhsp());
        UASSERT_OBJ(refp, assignp, "Pull target has no variable reference");
        refp->access(VAccess::WRITE);
        assignp->dtypeFrom(assignp->lhsp());
        assignp->strengthSpecp(new AstStrengthSpec{flp, VStrength::PULL, VStrength::PULL});
        AstAlways* const alwaysp = new AstAlways{assignp};
        nodep->replaceWith(alwaysp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        FourstateLogicTypePropagator{alwaysp};
        iterate(alwaysp);
    }
    void visit(AstModportVarRef* const nodep) override {
        AstVar* const originalVarp = nodep->varp();
        const bool splitVarp = originalVarp && needsSplitting(originalVarp->dtypep());
        const bool splitExprp = nodep->exprp() && isFourstate(nodep->exprp());
        if (!splitVarp && !splitExprp) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(originalVarp, nodep, "Four-state modport item must resolve to a variable");
        splitVar(originalVarp);
        AstNodeExpr* const originalExprp
            = nodep->exprp() ? nodep->exprp()->unlinkFrBack() : nullptr;
        AstModportVarRef* const xzp
            = originalExprp
                  ? new AstModportVarRef{nodep->fileline(), nodep->name() + FOURSTATE_XZ_SUFFIX,
                                         getFourstateExpressionXZ(originalExprp),
                                         nodep->direction()}
                  : new AstModportVarRef{nodep->fileline(), nodep->name() + FOURSTATE_XZ_SUFFIX,
                                         nodep->direction()};
        xzp->varp(getSplittedXZ(originalVarp));
        nodep->varp(getSplittedValue(originalVarp));
        if (originalExprp) {
            nodep->exprp(getFourstateExpressionValue(originalExprp));
            pushDeletep(originalExprp);
        }
        nodep->addNextHere(xzp);
    }
    void visit(AstNodeModule* const nodep) override {
        VL_RESTORER(m_currentTmpSpotp);
        VL_RESTORER(m_modp);
        VL_RESTORER_COPY(m_tmpUnusedVarps);
        // Only reusable-library temporary names must be independent of modules visited earlier.
        // Preserve the legacy global generator for ordinary modules.
        if (v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(nodep)) {
            m_libraryTmpNames.reset();
        }
        m_modp = nodep;
        m_currentTmpSpotp = nodep->stmtsp();
        iterateChildren(nodep);
    }
    void visit(AstNodeStmt* const nodep) override {
        VL_RESTORER(m_currentStmtp);
        TmpVarsReleaser tmpVarsReleaser{*this};
        m_currentStmtp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNode* const nodep) override { iterateChildren(nodep); }

public:
    static std::pair<AstNodeExpr*, AstNodeExpr*>
    newResolvedTriDrivers(std::vector<std::pair<AstNodeExpr*, AstNodeExpr*>> drivers) {
        UASSERT(!drivers.empty(), "Cannot resolve an empty four-state driver set");
        std::vector<FourstatePair> exprps;
        exprps.reserve(drivers.size());
        for (const auto& driver : drivers) { exprps.push_back({driver.first, driver.second}); }
        const FourstatePair result = buildTree(std::move(exprps), triReducer);
        return {result.valuep, result.xzp};
    }

    explicit FourstateVisitor(AstNetlist* const netlistp)
        : m_tmpNames{"__VfourstateTmp"}
        , m_libraryTmpNames{"__VfourstateTmp"}
        , m_fourstateGeneratorValueVisitor{*this}
        , m_fourstateGeneratorXZVisitor{*this} {
        { FourstateLogicTypePropagator{netlistp}; }
        iterate(netlistp);
        triorTriandReduce(m_assignWToTriand, triandReducer, false);
        triorTriandReduce(m_assignWToTrior, triorReducer, false);
        triorTriandReduce(m_assignWToWire, triReducer, true);
        V3Error::abortIfErrors();
        { FourstateLogicTypePropagator{netlistp}; }
        std::vector<AstNodeVarRef*> lateSFormatRefs;
        netlistp->foreach([&lateSFormatRefs](AstNodeExpr* const nodep) {
            if (VN_IS(nodep, NodeFTaskRef)) {
                // Changing it in type propagator is unnecessary since those will be 100% handled
                return;
            }
            if (isFourstate(nodep)) {
                if (AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef);
                    refp && VN_IS(refp->backp(), SFormatF)) {
                    // Randomize can clone SMT formatting fragments after their original
                    // SFormatF has already been visited. Defer these direct arguments until the
                    // completeness scan, then lower them without another whole-netlist pass.
                    lateSFormatRefs.push_back(refp);
                    return;
                }
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: This four-state expression has not been handled");
            }
        });
        for (AstNodeVarRef* const refp : lateSFormatRefs) {
            AstConcat* const packedp
                = new AstConcat{refp->fileline(), getFourstateExpressionXZ(refp),
                                getFourstateExpressionValue(refp)};
            AstSFormatArg* const newp
                = new AstSFormatArg{refp->fileline(), VFormatAttr::FOURSTATE_UNSIGNED, packedp};
            refp->replaceWith(newp);
            pushDeletep(refp);
            FourstateLogicTypePropagator{newp};
        }
        V3Error::abortIfErrors();
        for (AstVar* const varp : m_varpsToRemove) varp->unlinkFrBack()->deleteTree();
    }

    static void
    resolveScopedNetDrivers(AstNetlist* const netlistp,
                            const std::map<const AstVarScope*, AstVarScope*>& aliases) {
        class Collector final : public VNVisitor {
            struct DriverInstance final {
                const AstScope* scopep = nullptr;
                uint32_t id = 0;
                const std::string* scopeNamep = nullptr;

                bool operator<(const DriverInstance& rhs) const {
                    if (scopep != rhs.scopep) {
                        if (*scopeNamep != *rhs.scopeNamep) return *scopeNamep < *rhs.scopeNamep;
                        return std::less<const AstScope*>{}(scopep, rhs.scopep);
                    }
                    return id < rhs.id;
                }
            };

            struct VarScopeNameLess final {
                bool operator()(const AstVarScope* const lhs, const AstVarScope* const rhs) const {
                    if (lhs == rhs) return false;
                    if (lhs->name() != rhs->name()) return lhs->name() < rhs->name();
                    return std::less<const AstVarScope*>{}(lhs, rhs);
                }
            };

            using DriverPair = std::pair<AstAssignW*, AstAssignW*>;
            struct DriverCopies final {
                std::vector<AstAssignW*> valueps;
                std::vector<AstAssignW*> xzps;
            };
            std::map<std::pair<const AstScope*, const AstVar*>, AstVarScope*> m_varScopes;
            std::vector<std::pair<AstAssignW*, AstScope*>> m_assignps;
            AstScope* m_scopep = nullptr;
            uint32_t m_scopedDriverNum = 0;

            static AstVarRef* packedBaseRefp(AstNodeExpr* exprp) {
                while (AstSel* const selp = VN_CAST(exprp, Sel)) exprp = selp->fromp();
                return VN_CAST(exprp, VarRef);
            }

            void visit(AstScope* const nodep) override {
                VL_RESTORER(m_scopep);
                m_scopep = nodep;
                iterateChildren(nodep);
            }
            void visit(AstVarScope* const nodep) override {
                m_varScopes.emplace(std::make_pair(nodep->scopep(), nodep->varp()), nodep);
                iterateChildren(nodep);
            }
            void visit(AstAssignW* const nodep) override {
                if (m_scopep && nodep->fourstateNetDriverId()) {
                    m_assignps.emplace_back(nodep, m_scopep);
                }
                iterateChildren(nodep);
            }
            void visit(AstNode* const nodep) override { iterateChildren(nodep); }

        public:
            explicit Collector(AstNetlist* const netlistp,
                               const std::map<const AstVarScope*, AstVarScope*>& aliases) {
                const auto statsStage = [](const char* const name) {
                    if (v3Global.opt.stats()) V3Stats::statsStage(name);
                };
                iterate(netlistp);
                statsStage("fourstate-scoped-collect");

                // Port reconnection can make an unpaired temporary the canonical alias.
                // Canonicalize both halves of every original scoped A/B pair before
                // matching drivers; the surviving AstVar's declaration alone is not enough.
                const auto canonical = [&](AstVarScope* const vscp) {
                    AstVarScope* resultp = vscp;
                    for (size_t depth = 0; depth <= aliases.size(); ++depth) {
                        const auto it = aliases.find(resultp);
                        if (it == aliases.end() || it->second == resultp) return resultp;
                        resultp = it->second;
                    }
                    UASSERT_OBJ(false, vscp, "Cycle in scoped net aliases");
                    return resultp;
                };
                std::map<AstVarScope*, AstVarScope*> complementToValue;
                std::map<AstVarScope*, AstVarScope*> valueToComplement;
                for (const auto& entry : m_varScopes) {
                    AstVar* const complementp = entry.first.second->fourstateComplementp();
                    if (!complementp) continue;
                    const auto xzIt = m_varScopes.find({entry.first.first, complementp});
                    if (xzIt == m_varScopes.end()) continue;
                    AstVarScope* const xzVscp = canonical(xzIt->second);
                    AstVarScope* const valueVscp = canonical(entry.second);
                    complementToValue.emplace(xzVscp, valueVscp);
                    valueToComplement.emplace(valueVscp, xzVscp);
                }
                statsStage("fourstate-scoped-complements");

                // Cache names once per scope. Driver grouping keeps scope identity, while
                // stable names order the drivers that later receive generated field names.
                // Populate the cache before taking references to its immutable strings.
                std::unordered_map<const AstScope*, std::string> scopeNames;
                for (const auto& scopedAssign : m_assignps) {
                    const AstScope* const scopep = scopedAssign.second;
                    if (scopeNames.find(scopep) == scopeNames.end()) {
                        scopeNames.emplace(scopep, scopep->name());
                    }
                }
                std::map<DriverInstance, DriverCopies> pairs;
                for (const auto& scopedAssign : m_assignps) {
                    AstAssignW* const assignp = scopedAssign.first;
                    AstVarRef* const refp = packedBaseRefp(assignp->lhsp());
                    if (!refp || !refp->varScopep()) continue;
                    const DriverInstance instance{scopedAssign.second,
                                                  assignp->fourstateNetDriverId(),
                                                  &scopeNames.at(scopedAssign.second)};
                    DriverCopies& copies = pairs[instance];
                    (assignp->fourstateNetDriverPlane() == 1 ? copies.valueps : copies.xzps)
                        .push_back(assignp);
                }
                statsStage("fourstate-scoped-pairs");

                std::map<AstVarScope*, std::vector<DriverPair>, VarScopeNameLess> targets;
                uint64_t candidatePairs = 0;
                for (const auto& driver : pairs) {
                    candidatePairs
                        += driver.second.xzps.empty()
                               ? driver.second.valueps.size()
                               : (static_cast<uint64_t>(driver.second.valueps.size())
                                  * driver.second.xzps.size());
                    for (AstAssignW* const valuep : driver.second.valueps) {
                        AstVarRef* const valueRefp = packedBaseRefp(valuep->lhsp());
                        if (!valueRefp || !valueRefp->varScopep()) continue;
                        AstVarScope* const valueVscp = canonical(valueRefp->varScopep());
                        if (driver.second.xzps.empty()) {
                            const auto xzIt = valueToComplement.find(valueVscp);
                            UASSERT_OBJ(xzIt != valueToComplement.end(), valuep,
                                        "Known four-state net driver has no X/Z target");
                            AstNodeExpr* const xzLhsp = valuep->lhsp()->cloneTree(false);
                            AstVarRef* const xzRefp = packedBaseRefp(xzLhsp);
                            UASSERT_OBJ(xzRefp, valuep,
                                        "Known four-state net driver has an invalid X/Z target");
                            xzRefp->varScopep(xzIt->second);
                            xzRefp->varp(xzIt->second->varp());
                            AstConst* const zerop
                                = new AstConst{valuep->fileline(), AstConst::WidthedValue{},
                                               xzLhsp->width(), 0};
                            AstAssignW* const xzp
                                = new AstAssignW{valuep->fileline(), xzLhsp, zerop};
                            xzp->dtypeFrom(xzLhsp);
                            xzp->fourstateNetDriverId(valuep->fourstateNetDriverId());
                            xzp->fourstateNetDriverPlane(2);
                            xzp->fourstateNetDriverLsb(valuep->fourstateNetDriverLsb());
                            xzp->fourstateNetDriverWidth(valuep->fourstateNetDriverWidth());
                            xzp->fourstateStrength0(valuep->fourstateStrength0());
                            xzp->fourstateStrength1(valuep->fourstateStrength1());
                            valuep->addNextHere(xzp);
                            targets[valueVscp].emplace_back(valuep, xzp);
                            continue;
                        }
                        for (AstAssignW* const xzp : driver.second.xzps) {
                            AstVarRef* const xzRefp = packedBaseRefp(xzp->lhsp());
                            if (!xzRefp || !xzRefp->varScopep()) continue;
                            AstVarScope* const xzVscp = canonical(xzRefp->varScopep());
                            const auto valueIt = complementToValue.find(xzVscp);
                            if (valueIt == complementToValue.end()
                                || valueIt->second != valueVscp) {
                                continue;
                            }
                            targets[valueVscp].emplace_back(valuep, xzp);
                        }
                    }
                }
                statsStage("fourstate-scoped-targets");

                uint64_t quadraticRangeChecks = 0;
                size_t maxTargetDrivers = 0;
                ScopedDriverStats driverStats;
                for (const auto& target : targets) {
                    const size_t driverCount = target.second.size();
                    maxTargetDrivers = std::max(maxTargetDrivers, driverCount);
                    if (driverCount > 1) {
                        quadraticRangeChecks += (static_cast<uint64_t>(driverCount)
                                                 * (driverCount - 1))
                                                / 2;
                    }
                    AstVar* const varp = target.first->varp();
                    switch (varp->varType()) {
                    case VVarType::TRIOR:
                        FourstateVisitor::reduceAssignWs(target.second,
                                                         FourstateVisitor::triorReducer, false,
                                                         true, &m_scopedDriverNum, &driverStats);
                        break;
                    case VVarType::TRIAND:
                        FourstateVisitor::reduceAssignWs(target.second,
                                                         FourstateVisitor::triandReducer, false,
                                                         true, &m_scopedDriverNum, &driverStats);
                        break;
                    default:
                        FourstateVisitor::reduceAssignWs(target.second,
                                                         FourstateVisitor::triReducer, true, true,
                                                         &m_scopedDriverNum, &driverStats);
                        break;
                    }
                }
                if (v3Global.opt.stats()) {
                    V3Stats::addStat("Four-state, Scoped driver assignments", m_assignps.size());
                    V3Stats::addStat("Four-state, Scoped driver candidate pairs", candidatePairs);
                    V3Stats::addStat("Four-state, Scoped driver targets", targets.size());
                    V3Stats::addStat("Four-state, Scoped maximum drivers per target",
                                     maxTargetDrivers);
                    V3Stats::addStat("Four-state, Scoped quadratic range checks avoided",
                                     quadraticRangeChecks);
                    V3Stats::addStat("Four-state, Scoped disjoint targets",
                                     driverStats.disjointTargets);
                    V3Stats::addStat("Four-state, Scoped disjoint target drivers",
                                     driverStats.disjointDrivers);
                    V3Stats::addStat("Four-state, Scoped fallback targets",
                                     driverStats.fallbackTargets);
                    V3Stats::addStat("Four-state, Scoped fallback target drivers",
                                     driverStats.fallbackDrivers);
                    V3Stats::addStat("Four-state, Scoped maximum fallback drivers",
                                     driverStats.maxFallbackDrivers);
                }
                statsStage("fourstate-scoped-reduce");
            }
            ~Collector() override = default;
        };

        { Collector{netlistp, aliases}; }
    }
    ~FourstateVisitor() override = default;
};

void V3Fourstate::fourstateAll(AstNetlist* netlistp) {
    UINFO(2, __FUNCTION__ << ":");
    { FourstateVisitor{netlistp}; }
    // Splitting a function return introduces output arguments, changing the purity
    // of calls that earlier constant folding may already have cached.
    VIsCached::clearCacheTree();
    v3Global.setFourstateHandled();
    V3Global::dumpCheckGlobalTree("fourstate", 0, dumpTreeEitherLevel() >= 6);
}

namespace {

class FourstateLateNetDriverVisitor final : public VNVisitor {
    struct RefKey final {
        const AstVar* varp = nullptr;
        string dotted;
        uint32_t lsb = 0;
        uint32_t width = 0;
        bool selected = false;

        bool operator<(const RefKey& rhs) const {
            if (varp != rhs.varp) return std::less<const AstVar*>{}(varp, rhs.varp);
            if (dotted != rhs.dotted) return dotted < rhs.dotted;
            if (lsb != rhs.lsb) return lsb < rhs.lsb;
            if (width != rhs.width) return width < rhs.width;
            return selected < rhs.selected;
        }
    };
    struct DriverKey final {
        RefKey lhs;
        RefKey rhs;

        bool operator<(const DriverKey& other) const {
            if (lhs < other.lhs) return true;
            if (other.lhs < lhs) return false;
            return rhs < other.rhs;
        }
    };
    struct DriverPlanes final {
        std::vector<AstAssignW*> valueps;
        std::vector<AstAssignW*> xzps;
    };
    struct KnownDriver final {
        AstAssignW* valuep = nullptr;
        uint32_t lsb = 0;
        uint32_t width = 0;
        bool selected = false;
    };

    std::map<const AstVar*, AstVar*> m_complementToValue;
    std::map<DriverKey, DriverPlanes> m_drivers;
    std::vector<KnownDriver> m_knownDrivers;
    bool m_collectComplements = true;
    uint32_t m_driverId = 0;
    uint64_t m_taggedDrivers = 0;

    static AstNodeVarRef* packedBaseRefp(AstNodeExpr* exprp, uint32_t& lsb, uint32_t& width,
                                          bool& selected) {
        lsb = 0;
        width = static_cast<uint32_t>(exprp->width());
        selected = false;
        while (AstSel* const selp = VN_CAST(exprp, Sel)) {
            const AstConst* const constp = VN_CAST(selp->lsbp(), Const);
            if (!constp) return nullptr;
            lsb += constp->toUInt();
            selected = true;
            exprp = selp->fromp();
        }
        return VN_CAST(exprp, NodeVarRef);
    }

    static RefKey refKey(const AstNodeVarRef* const refp, const AstVar* const normalizedVarp,
                         const uint32_t lsb, const uint32_t width, const bool selected) {
        const AstVarXRef* const xrefp = VN_CAST(refp, VarXRef);
        return {normalizedVarp, xrefp ? xrefp->dotted() : string{}, lsb, width, selected};
    }

    std::pair<AstVar*, uint8_t> normalize(AstVar* const varp) const {
        if (varp->fourstateComplementp()) return {varp, 1};
        const auto it = m_complementToValue.find(varp);
        if (it != m_complementToValue.end()) return {it->second, 2};
        return {nullptr, 0};
    }

    void visit(AstVar* const nodep) override {
        if (m_collectComplements) {
            AstVar* const complementp = nodep->fourstateComplementp();
            if (!complementp) return;
            m_complementToValue.emplace(complementp, nodep);
        }
    }
    void visit(AstAssignW* const nodep) override {
        if (m_collectComplements) return;
        m_driverId = std::max(m_driverId, nodep->fourstateNetDriverId());
        if (nodep->fourstateNetDriverId()) return;
        uint32_t lhsLsb = 0;
        uint32_t lhsWidth = 0;
        uint32_t rhsLsb = 0;
        uint32_t rhsWidth = 0;
        bool lhsSelected = false;
        bool rhsSelected = false;
        AstNodeVarRef* const lhsRefp
            = packedBaseRefp(nodep->lhsp(), lhsLsb, lhsWidth, lhsSelected);
        AstNodeVarRef* const rhsRefp
            = packedBaseRefp(nodep->rhsp(), rhsLsb, rhsWidth, rhsSelected);
        if (!lhsRefp || !rhsRefp) return;
        const std::pair<AstVar*, uint8_t> lhs = normalize(lhsRefp->varp());
        const std::pair<AstVar*, uint8_t> rhs = normalize(rhsRefp->varp());
        if (lhs.first && lhs.second == 1 && lhs.first->isNet() && !rhs.first
            && !rhsRefp->varp()->dfgTriLowered()) {
            m_knownDrivers.push_back({nodep, lhsLsb, lhsWidth, lhsSelected});
            return;
        }
        if (!lhs.first || !rhs.first || lhs.second != rhs.second || !lhs.first->isNet()) return;
        DriverPlanes& planes = m_drivers[{refKey(lhsRefp, lhs.first, lhsLsb, lhsWidth, lhsSelected),
                                          refKey(rhsRefp, rhs.first, rhsLsb, rhsWidth,
                                                 rhsSelected)}];
        (lhs.second == 1 ? planes.valueps : planes.xzps).push_back(nodep);
    }
    void visit(AstNode* const nodep) override { iterateChildren(nodep); }

public:
    explicit FourstateLateNetDriverVisitor(AstNetlist* const netlistp) {
        // Modules are not guaranteed to precede their instances in tree order. Collect all A/B
        // declarations before matching late assignments that can reference another module.
        iterate(netlistp);
        m_collectComplements = false;
        iterate(netlistp);
        // V3Inst creates a value-plane-only assignment when a two-state output port drives a
        // four-state net.  Tag it now so the scoped resolver can materialize its known-zero X/Z
        // plane after the intervening constant-folding pass.  Creating a constant X/Z assignment
        // here would let that pass turn it into an initializer and lose the driver identity.
        for (const KnownDriver& driver : m_knownDrivers) {
            const uint32_t id = ++m_driverId;
            driver.valuep->fourstateNetDriverId(id);
            driver.valuep->fourstateNetDriverPlane(1);
            if (driver.selected) {
                driver.valuep->fourstateNetDriverLsb(driver.lsb);
                driver.valuep->fourstateNetDriverWidth(driver.width);
            }
            ++m_taggedDrivers;
        }
        for (const auto& driver : m_drivers) {
            const size_t pairs = std::min(driver.second.valueps.size(), driver.second.xzps.size());
            for (size_t i = 0; i < pairs; ++i) {
                const uint32_t id = ++m_driverId;
                driver.second.valueps[i]->fourstateNetDriverId(id);
                driver.second.valueps[i]->fourstateNetDriverPlane(1);
                driver.second.xzps[i]->fourstateNetDriverId(id);
                driver.second.xzps[i]->fourstateNetDriverPlane(2);
                if (driver.first.lhs.selected) {
                    driver.second.valueps[i]->fourstateNetDriverLsb(driver.first.lhs.lsb);
                    driver.second.valueps[i]->fourstateNetDriverWidth(driver.first.lhs.width);
                    driver.second.xzps[i]->fourstateNetDriverLsb(driver.first.lhs.lsb);
                    driver.second.xzps[i]->fourstateNetDriverWidth(driver.first.lhs.width);
                }
                ++m_taggedDrivers;
            }
        }
        V3Stats::addStat("Four-state, Late net drivers", m_taggedDrivers);
    }
    ~FourstateLateNetDriverVisitor() override = default;
};

}  // namespace

void V3Fourstate::tagLateNetDrivers(AstNetlist* netlistp) {
    UINFO(2, __FUNCTION__ << ":");
    { FourstateLateNetDriverVisitor{netlistp}; }
}

std::pair<AstNodeExpr*, AstNodeExpr*>
V3Fourstate::newResolvedTriDrivers(std::vector<std::pair<AstNodeExpr*, AstNodeExpr*>> drivers) {
    return FourstateVisitor::newResolvedTriDrivers(std::move(drivers));
}

void V3Fourstate::resolveScopedNetDrivers(
    AstNetlist* netlistp, const std::map<const AstVarScope*, AstVarScope*>& aliases) {
    UINFO(2, __FUNCTION__ << ":");
    FourstateVisitor::resolveScopedNetDrivers(netlistp, aliases);
    V3Error::abortIfErrors();
}
