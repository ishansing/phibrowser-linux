// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SITE_MENU_H_
#define CLIENT_SITE_MENU_H_

#include <string>
#include <vector>

#include "client/overlay_content.h"
#include "client/site_info.h"

namespace phi_client {

// The rows' ids (the overlay's result names one).
namespace site_menu_id {
inline constexpr char kSiteSettings[] = "site_settings";
inline constexpr char kCache[] = "cache";
inline constexpr char kCookie[] = "cookie";
inline constexpr char kMore[] = "more";
inline constexpr char kContentBlocking[] = "content_blocking";
inline constexpr char kShowPath[] = "show_path";
inline constexpr char kSecurity[] = "security";
}  // namespace site_menu_id

// The order of the two data rows of a Site Settings menu: Mac's address bar
// menu has Clear Cache then Clear Cookie (WebContentAddressBarMenu.swift:
// 120-150), the Extensions popup's Settings menu Clear Cookie then Clear
// Cache (ExtensionList.swift:719-733).
enum class SiteSettingsOrder {
  kCacheThenCookie,
  kCookieThenCache,
};

// The rows of a Site Settings menu: the two data rows in `order`, a
// separator, More Settings. Ids as site_menu_id.
std::vector<MenuItem> SiteSettingsItems(SiteSettingsOrder order);

// The connection row's text for `security` ("secure", "partial", "insecure",
// "unknown"; Mac securityStatusText, WebContentAddressBarMenu.swift:296-306);
// "" for anything else.
std::string SecurityRowLabel(const std::string& security);

// The Balanced address bar's menu (Mac WebContentAddressBarMenu.swift:
// 188-239) at (x, y) of the client area: Site Settings with its submenu,
// "Content blocking on this site" ticked while blocking applies (only when
// `site` has the row), a separator, "Always Show URL Path" ticked when
// `always_show_path`, and, only when `site.security` is not empty (not a
// chrome: or phi: page), a separator and the connection row. Not built:
// Share; there are no icons and no red text (the overlay's rows have
// neither).
MenuSpec BuildSiteMenu(const SiteInfo& site,
                       bool always_show_path,
                       int x,
                       int y);

}  // namespace phi_client

#endif  // CLIENT_SITE_MENU_H_
