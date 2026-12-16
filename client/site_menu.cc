// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/site_menu.h"

#include <string>
#include <utility>
#include <vector>

#include "client/i18n.h"
#include "client/overlay_content.h"
#include "client/site_info.h"

namespace phi_client {

namespace {

MenuItem Row(const char* id, const char* key) {
  MenuItem item;
  item.id = id;
  item.label = std::string(i18n::T(key));
  return item;
}

MenuItem Separator() {
  MenuItem item;
  item.separator = true;
  return item;
}

}  // namespace

std::vector<MenuItem> SiteSettingsItems(SiteSettingsOrder order) {
  MenuItem cache =
      Row(site_menu_id::kCache, "browser.addressBarMenu.clearCacheAction");
  MenuItem cookie =
      Row(site_menu_id::kCookie, "browser.addressBarMenu.clearCookiesAction");
  std::vector<MenuItem> items;
  if (order == SiteSettingsOrder::kCacheThenCookie) {
    items.push_back(std::move(cache));
    items.push_back(std::move(cookie));
  } else {
    items.push_back(std::move(cookie));
    items.push_back(std::move(cache));
  }
  items.push_back(Separator());
  items.push_back(Row(site_menu_id::kMore,
                      "browser.addressBarMenu.openBrowserSettingsAction"));
  return items;
}

std::string SecurityRowLabel(const std::string& security) {
  // Mac securityStatusText (WebContentAddressBarMenu.swift:296-306): no
  // information, not fully secure (a mixed page), secure, else not secure.
  const char* key = nullptr;
  if (security == "unknown") {
    key = "browser.addressBarMenu.security.unknownStatus";
  } else if (security == "partial") {
    key = "browser.addressBarMenu.security.partiallySecureStatus";
  } else if (security == "secure") {
    key = "browser.addressBarMenu.security.secureStatus";
  } else if (security == "insecure") {
    key = "browser.addressBarMenu.security.notSecureStatus";
  }
  return key ? std::string(i18n::T(key)) : std::string();
}

MenuSpec BuildSiteMenu(const SiteInfo& site,
                       bool always_show_path,
                       int x,
                       int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  // :188-192; the submenu in this menu's order (:120-166).
  MenuItem settings = Row(site_menu_id::kSiteSettings,
                          "browser.addressBarMenu.siteSettingsAction");
  settings.submenu = SiteSettingsItems(SiteSettingsOrder::kCacheThenCookie);
  menu.items.push_back(std::move(settings));
  // :194-203.
  if (site.content_blocking) {
    MenuItem blocking = Row(site_menu_id::kContentBlocking,
                            "browser.addressBarMenu.contentBlocking.toggle");
    blocking.checked = *site.content_blocking;
    menu.items.push_back(std::move(blocking));
  }
  menu.items.push_back(Separator());
  // :207-216.
  MenuItem path =
      Row(site_menu_id::kShowPath, "browser.addressBarMenu.showFullURLToggle");
  path.checked = always_show_path;
  menu.items.push_back(std::move(path));
  // :218-239: only for a page that has a connection state (not chrome: or
  // phi:, whose security is the framework's empty string). Enabled with or
  // without a certificate; the action is the caller's.
  const std::string label = SecurityRowLabel(site.security);
  if (!label.empty()) {
    menu.items.push_back(Separator());
    MenuItem security;
    security.id = site_menu_id::kSecurity;
    security.label = label;
    // :222-237, :389-395: red for every state but "secure"; no icon here.
    security.critical = site.security != "secure";
    menu.items.push_back(std::move(security));
  }
  return menu;
}

}  // namespace phi_client
