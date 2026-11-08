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

#ifndef VERILATOR_V3ORDER_H_
#define VERILATOR_V3ORDER_H_

#include "config_build.h"
#include "verilatedos.h"

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <unordered_map>
#include <vector>

class AstCFunc;
class AstIface;
class AstNetlist;
class AstSenItem;
class AstSenTree;
class AstVarScope;

namespace V3Sched {
struct LogicByScope;
};  // namespace V3Sched

//============================================================================

namespace V3Order {

// Callable to add extra external Triggers to a variable
using ExternalDomainsProvider = std::function<void(const AstVarScope*, std::vector<AstSenTree*>&)>;
using VirtIfaceMember = std::pair<const AstIface*, std::string>;
struct VirtIfaceMemberLess final {
    bool operator()(const VirtIfaceMember& lhs, const VirtIfaceMember& rhs) const;
};
using VirtIfaceMemberReads = std::set<VirtIfaceMember, VirtIfaceMemberLess>;
using ExternalLogicDomainsProvider
    = std::function<void(const VirtIfaceMemberReads&, std::vector<AstSenTree*>&)>;
// Map from Trigger Sensitivity tree to original Sensitivity tree
using TrigToSenMap = std::unordered_map<const AstSenTree*, const AstSenTree*>;

AstCFunc* order(AstNetlist* netlistp,  //
                const std::vector<V3Sched::LogicByScope*>& logic,  //
                const TrigToSenMap& trigToSen,  //
                const string& tag,  //
                bool parallel,  //
                bool slow,  //
                const ExternalDomainsProvider& externalDomains,
                const ExternalLogicDomainsProvider& externalLogicDomains = {}) VL_MT_DISABLED;

void selfTest() VL_MT_DISABLED;

std::string virtIfaceMemberName(const VirtIfaceMember& member);

};  // namespace V3Order

#endif  // Guard
