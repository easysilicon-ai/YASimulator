// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Block code ordering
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
// V3Order's Transformations:
//
//  Compute near optimal scheduling of always/wire statements
//  Make a graph of the entire netlist
//
//      For seq logic
//          Add logic_sensitive_vertex for this list of SenItems
//              Add edge for each sensitive_var->logic_sensitive_vertex
//          For AlwaysPre's
//              Add vertex for this logic
//                  Add edge logic_sensitive_vertex->logic_vertex
//                  Add edge logic_consumed_var_PREVAR->logic_vertex
//                  Add edge logic_vertex->logic_generated_var (same as if comb)
//                  Add edge logic_vertex->generated_var_PREORDER
//                      Cutable dependency to attempt to order dlyed
//                      assignments to avoid saving state, thus we prefer
//                              a <= b ...      As the opposite order would
//                              b <= c ...      require the old value of b.
//                  Add edge consumed_var_POST->logic_vertex
//                      This prevents a consumer of the "early" value to be
//                      scheduled after we've changed to the next-cycle value
//          For Logic
//              Add vertex for this logic
//                  Add edge logic_sensitive_vertex->logic_vertex
//                  Add edge logic_generated_var_PREORDER->logic_vertex
//                      This ensures the AlwaysPre gets scheduled before this logic
//                  Add edge logic_vertex->consumed_var_PREVAR
//                  Add edge logic_vertex->consumed_var_POSTVAR
//                  Add edge logic_vertex->logic_generated_var (same as if comb)
//          For AlwaysPost's
//              Add vertex for this logic
//                  Add edge logic_sensitive_vertex->logic_vertex
//                  Add edge logic_consumed_var->logic_vertex (same as if comb)
//                  Add edge logic_vertex->logic_generated_var (same as if comb)
//                  Add edge consumed_var_POST->logic_vertex (same as if comb)
//
//      For comb logic
//          For comb logic
//              Add vertex for this logic
//              Add edge logic_consumed_var->logic_vertex
//              Add edge logic_vertex->logic_generated_var
//                  Mark it cutable, as circular logic may require
//                  the generated signal to become a primary input again.
//
//
//
//   Rank the graph starting at INPUTS (see V3Graph)
//
//   Visit the graph's logic vertices in ranked order
//      For all logic vertices with all inputs already ordered
//         Make ordered block for this module
//         For all ^^ in same domain
//              Move logic to ordered activation
//      When we have no more choices, we move to the next module
//      and make a new block.  Add that new activation block to the list of calls to make.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3OrderInternal.h"
#include "V3Sched.h"
#include "V3Stats.h"

#include <memory>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

void V3Order::orderOrderGraph(OrderGraph& graph, const std::string& tag) {
    // Dump data
    if (dumpGraphLevel()) graph.dumpDotFilePrefixed(tag + "_orderg_pre");

    // Break cycles. Note that the OrderGraph only contains cuttable cycles
    // (soft constraints). Actual logic loops must have been eliminated by
    // the introduction of Hybid sensitivity expressions, before invoking
    // ordering (e.g. in V3SchedAcyclic).
    graph.acyclic(&V3GraphEdge::followAlwaysTrue);
    if (dumpGraphLevel()) graph.dumpDotFilePrefixed(tag + "_orderg_acyc");

    // Assign ranks so we know what to follow, then sort vertices and edges by that ordering
    graph.order();
    if (dumpGraphLevel()) graph.dumpDotFilePrefixed(tag + "_orderg_order");
}

//######################################################################

bool V3Order::VirtIfaceMemberLess::operator()(const VirtIfaceMember& lhs,
                                               const VirtIfaceMember& rhs) const {
    if (lhs.first != rhs.first) {
        if (!lhs.first || !rhs.first) {
            return std::less<const AstIface*>{}(lhs.first, rhs.first);
        }
        if (lhs.first->name() != rhs.first->name()) return lhs.first->name() < rhs.first->name();
        return std::less<const AstIface*>{}(lhs.first, rhs.first);
    }
    return lhs.second < rhs.second;
}

std::string V3Order::virtIfaceMemberName(const VirtIfaceMember& member) {
    return (member.first ? member.first->name() : "<no-interface>") + "." + member.second;
}

void V3Order::selfTest() {
    FileLine* const flp = new FileLine{FileLine::commandLineFilename()};
    AstIface* const ap = new AstIface{flp, "A", ""};
    AstIface* const sameNamep = new AstIface{flp, "A", ""};
    AstIface* const bp = new AstIface{flp, "B", ""};
    {
        // Unbound interface types use null keys. Check both comparison directions,
        // member ordering and same-name interface declarations as one ordered set.
        const std::vector<VirtIfaceMember> keys{{nullptr, "a"}, {nullptr, "b"},
                                               {ap, "a"}, {ap, "b"},
                                               {sameNamep, "a"}, {bp, "a"}};
        const VirtIfaceMemberLess less;
        UASSERT(virtIfaceMemberName({nullptr, "a"}) == "<no-interface>.a",
                "Unbound interface member diagnostics must not dereference null");
        UASSERT(virtIfaceMemberName({ap, "a"}) == "A.a",
                "Bound interface member diagnostics must preserve their names");
        for (const VirtIfaceMember& a : keys) {
            UASSERT(!less(a, a), "Interface member ordering must be irreflexive");
            for (const VirtIfaceMember& b : keys) {
                UASSERT(!(less(a, b) && less(b, a)),
                        "Interface member ordering must be asymmetric");
                for (const VirtIfaceMember& c : keys) {
                    UASSERT(!less(a, b) || !less(b, c) || less(a, c),
                            "Interface member ordering must be transitive");
                }
            }
        }
        VirtIfaceMemberReads ordered;
        ordered.insert(keys.rbegin(), keys.rend());
        ordered.insert(keys.begin(), keys.end());
        UASSERT(ordered.size() == keys.size(), "Interface member keys must remain distinct");
        UASSERT(ordered.count({nullptr, "a"}) && ordered.count({nullptr, "b"}),
                "Unbound interface members must be retained");
    }
    VL_DO_DANGLING(ap->deleteTree(), ap);
    VL_DO_DANGLING(sameNamep->deleteTree(), sameNamep);
    VL_DO_DANGLING(bp->deleteTree(), bp);
}

AstCFunc* V3Order::order(AstNetlist* netlistp,  //
                         const std::vector<V3Sched::LogicByScope*>& logic,  //
                         const V3Order::TrigToSenMap& trigToSen,
                         const string& tag,  //
                         bool parallel,  //
                         bool slow,  //
                         const ExternalDomainsProvider& externalDomains,
                         const ExternalLogicDomainsProvider& externalLogicDomains) {
    // Build the OrderGraph
    const std::unique_ptr<OrderGraph> graph
        = buildOrderGraph(netlistp, logic, trigToSen, parallel, tag);
    V3Stats::addStat("Scheduling, '" + tag + "' order graph edges", graph->edgeCount());
    V3Stats::addStat("Scheduling, '" + tag + "' order graph vertices",
                     graph->vertices().size());
    // Order it
    orderOrderGraph(*graph, tag);
    // Assign sensitivity domains to combinational logic
    processDomains(netlistp, *graph, tag, externalDomains, externalLogicDomains);
    // Build the move graph
    OrderMoveDomScope::clear();
    const std::unique_ptr<OrderMoveGraph> moveGraphp = OrderMoveGraph::build(*graph, trigToSen);
    if (dumpGraphLevel() >= 9) moveGraphp->dumpDotFilePrefixed(tag + "_ordermv");

    // The ordered statements, if there are any
    AstNodeStmt* stmtsp = nullptr;
    if (!moveGraphp->empty()) {
        if (parallel) {
            stmtsp = createParallel(*moveGraphp, tag, slow);
        } else {
            stmtsp = createSerial(*moveGraphp, tag, slow);
        }
        // Should have consumed all vertices
        UASSERT(moveGraphp->empty(), "Unconsumed vertices remain in OrderMoveGraph");
    }
    OrderMoveDomScope::clear();

    // Dump data
    if (dumpGraphLevel()) graph->dumpDotFilePrefixed(tag + "_orderg_done");

    // Dispose of the remnants of the inputs
    for (auto* const lbsp : logic) lbsp->deleteActives();

    // If there is no resulting logic, then don't create an empty function
    if (!stmtsp) return nullptr;

    // Create the result function
    FileLine* const flp = netlistp->fileline();
    AstCFunc* const funcp = [&]() {
        AstScope* const scopeTopp = netlistp->topScopep()->scopep();
        AstCFunc* const resp = new AstCFunc{flp, "_eval_" + tag, scopeTopp, ""};
        resp->dontCombine(true);
        resp->isStatic(false);
        resp->isLoose(true);
        resp->slow(slow);
        resp->isConst(false);
        resp->declPrivate(true);
        scopeTopp->addBlocksp(resp);
        return resp;
    }();

    // Assemble the body
    if (v3Global.opt.profExec()) {
        funcp->addStmtsp(AstCStmt::profExecSectionPush(flp, "func " + tag));
    }
    funcp->addStmtsp(stmtsp);
    if (v3Global.opt.profExec()) {  //
        funcp->addStmtsp(AstCStmt::profExecSectionPop(flp, "func " + tag));
    }

    // Done
    return funcp;
}
