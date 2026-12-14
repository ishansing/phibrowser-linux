// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_URL_ROUTING_TABLE_H_
#define CLIENT_URL_ROUTING_TABLE_H_

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "client/url_rule_store.h"

namespace phi_client {

// The generic Incognito target of a rule (Mac incognitoRuleTargetId,
// SpaceManager.swift:380; the core's sync::kIncognitoRuleTargetId): a hit
// resolves to an Incognito Space, not to a Space of that id.
inline constexpr char kIncognitoRuleTarget[] = "space.incognito";

// The JSON of PhiFramework::SetSpaceRoutingTable (phi_framework_api.h:
// 1152-1164) for `rules`, the Mac's pushRoutingTableToChromium
// (SpaceManager.swift:7915-7970). `live_spaces` are the ids of the user
// Spaces that exist now (Mac isLiveURLRuleTarget, :7892-7903).
//
// Pushed: a rule whose target is a live user Space or the generic Incognito
// target, that is not an App rule (Mac :7930-7940 drops App rules; an "ask
// every time" rule goes with its flag, answered by the Space chooser; the
// Kiosk target is never offered on Linux; an Incognito Space's
// own runtime id is never a live target, :7922-7925). Each as {spaceId,
// host, pathPrefix (when it has one), ask, sortOrder}, the host in its
// routing-table form (the core's RuleHostForRouting: an internationalised
// label in its ASCII form). In the Mac's order (tie-break
// key, sort order, rule id; :7867-7885), the tie-break key being the target
// Space id (Mac's fallback without sync, :732-734) and the rule id the sync
// id, else the id: the framework keeps the first of two equally specific
// rules (phi_url_router.cc:238), so this order gives the Mac's choice.
//
// "spaceWindows" holds the generic Incognito target only, mapped to
// `incognito_window` (the Browser of the first Incognito Space a Phi window
// shows; 0: none, the id is left out): the framework opens such a hit
// straight there. Every hit for a user Space comes back through
// OnRouteURLToSpace, which keeps the link in the Phi window it came from
// (Mac :7955-7969, currentSpaceWindowMap :8305-8325).
std::string SpaceRoutingTableJson(const std::vector<UrlRule>& rules,
                                  const std::set<std::string>& live_spaces,
                                  int64_t incognito_window);

}  // namespace phi_client

#endif  // CLIENT_URL_ROUTING_TABLE_H_
