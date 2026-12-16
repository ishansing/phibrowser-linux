// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Balanced address bar's site menu as data (Mac
// WebContentAddressBarMenu.swift:116-243): the rows, their order and
// separators, the texts, the checkmark, the submenu's ids and its two orders.

#include "client/site_menu.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "client/overlay_content.h"
#include "client/site_info.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

SiteInfo Site(const std::string& security, bool certificate = false) {
  SiteInfo info;
  info.url = "https://a.test/x";
  info.security = security;
  info.has_certificate = certificate;
  return info;
}

// "-" for a separator, else the row's id.
std::vector<std::string> Ids(const std::vector<MenuItem>& items) {
  std::vector<std::string> ids;
  ids.reserve(items.size());
  for (const MenuItem& item : items) {
    ids.push_back(item.separator ? "-" : item.id);
  }
  return ids;
}

TEST(SiteMenuTest, SecureWithACertificateHasFourRowsInMacsOrder) {
  const MenuSpec menu = BuildSiteMenu(Site("secure", true), false, 10, 20);
  EXPECT_EQ(10, menu.x);
  EXPECT_EQ(20, menu.y);
  // Site Settings, a separator, Always Show URL Path, a separator, the
  // connection row (:188-239; Share is not built, and this site has no content
  // blocking row).
  EXPECT_EQ((std::vector<std::string>{"site_settings", "-", "show_path", "-",
                                      "security"}),
            Ids(menu.items));
  EXPECT_EQ("Site Settings", menu.items[0].label);
  EXPECT_EQ("Always Show URL Path", menu.items[2].label);
  EXPECT_EQ("Connection is secure", menu.items[4].label);
}

TEST(SiteMenuTest, NoSecurityAtAllHasNeitherTheSeparatorNorTheRow) {
  // A chrome: or phi: page: the framework's empty string (:218, :414-417).
  const MenuSpec menu = BuildSiteMenu(Site(""), false, 0, 0);
  EXPECT_EQ((std::vector<std::string>{"site_settings", "-", "show_path"}),
            Ids(menu.items));
}

TEST(SiteMenuTest, EachStateHasItsOwnText) {
  EXPECT_EQ("Unknown", SecurityRowLabel("unknown"));
  EXPECT_EQ("Connection is not fully secure", SecurityRowLabel("partial"));
  EXPECT_EQ("Connection is secure", SecurityRowLabel("secure"));
  EXPECT_EQ("Connection is not secure", SecurityRowLabel("insecure"));
  for (const char* state : {"unknown", "partial", "insecure"}) {
    const MenuSpec menu = BuildSiteMenu(Site(state), false, 0, 0);
    ASSERT_EQ(5u, menu.items.size()) << state;
    EXPECT_EQ(SecurityRowLabel(state), menu.items[4].label) << state;
  }
}

TEST(SiteMenuTest, TheConnectionRowIsDrawnEnabledWithOrWithoutACertificate) {
  // Mac draws it enabled and gives it no action without a certificate
  // (:224, :232-234): the action is the handler's, the row is the same.
  const MenuSpec with = BuildSiteMenu(Site("secure", true), false, 0, 0);
  const MenuSpec without = BuildSiteMenu(Site("secure", false), false, 0, 0);
  EXPECT_TRUE(with.items[4].enabled);
  EXPECT_TRUE(without.items[4].enabled);
  EXPECT_TRUE(with.items[4].submenu.empty());
}

// Mac WebContentAddressBarMenu.swift:218-239, :389-395: the title is red
// for every state that is not "secure".
TEST(SiteMenuTest, TheConnectionRowIsCriticalUnlessTheConnectionIsSecure) {
  for (const char* state : {"insecure", "partial", "unknown", "secure"}) {
    const MenuSpec menu = BuildSiteMenu(Site(state), false, 0, 0);
    ASSERT_EQ(5u, menu.items.size()) << state;
    EXPECT_EQ(std::string_view(state) != "secure", menu.items[4].critical)
        << state;
    EXPECT_EQ("", menu.items[4].icon) << state;
  }
}

TEST(SiteMenuTest, NoRowOfAPageWithoutAConnectionStateIsCritical) {
  const MenuSpec menu = BuildSiteMenu(Site(""), false, 0, 0);
  for (const MenuItem& item : menu.items) {
    EXPECT_FALSE(item.critical) << item.id;
  }
}

TEST(SiteMenuTest, TheCheckmarkFollowsTheSetting) {
  EXPECT_FALSE(BuildSiteMenu(Site("secure"), false, 0, 0).items[2].checked);
  EXPECT_TRUE(BuildSiteMenu(Site("secure"), true, 0, 0).items[2].checked);
  // No other row is ticked.
  const MenuSpec menu = BuildSiteMenu(Site("secure", true), true, 0, 0);
  for (size_t i = 0; i < menu.items.size(); ++i) {
    if (i != 2) {
      EXPECT_FALSE(menu.items[i].checked) << i;
    }
  }
}

TEST(SiteMenuTest, SiteSettingsOpensASubmenuInMacsOrderForThisMenu) {
  const MenuSpec menu = BuildSiteMenu(Site("secure"), false, 0, 0);
  const MenuItem& settings = menu.items[0];
  // Clear Cache, Clear Cookie, a separator, More Settings (:120-166).
  EXPECT_EQ((std::vector<std::string>{"cache", "cookie", "-", "more"}),
            Ids(settings.submenu));
  EXPECT_EQ("Clear Cache", settings.submenu[0].label);
  EXPECT_EQ("Clear Cookie", settings.submenu[1].label);
  EXPECT_EQ("More Settings", settings.submenu[3].label);
}

TEST(SiteMenuTest, ThePopupsSettingsMenuKeepsItsOrder) {
  // ExtensionList.swift:719-733: Clear Cookie, Clear Cache, a separator, More
  // Settings; the same ids as the other menu.
  const std::vector<MenuItem> items =
      SiteSettingsItems(SiteSettingsOrder::kCookieThenCache);
  EXPECT_EQ((std::vector<std::string>{"cookie", "cache", "-", "more"}),
            Ids(items));
  EXPECT_EQ("Clear Cookie", items[0].label);
  EXPECT_EQ("Clear Cache", items[1].label);
}

TEST(SiteMenuTest, HasNoShareOrExtensionsRow) {
  const MenuSpec menu = BuildSiteMenu(Site("secure", true), true, 0, 0);
  for (const MenuItem& item : menu.items) {
    EXPECT_EQ(std::string::npos, item.label.find("Share"));
    EXPECT_EQ(std::string::npos, item.label.find("Extensions"));
  }
}

TEST(SiteMenuTest, ASiteWithoutTheContentBlockingRowHasNone) {
  const MenuSpec menu = BuildSiteMenu(Site("secure", true), true, 0, 0);
  for (const MenuItem& item : menu.items) {
    EXPECT_NE(site_menu_id::kContentBlocking, item.id);
    EXPECT_EQ(std::string::npos, item.label.find("blocking"));
  }
}

TEST(SiteMenuTest, TheContentBlockingRowFollowsSiteSettings) {
  // After Site Settings, before the separator, ticked while blocking applies
  // (WebContentAddressBarMenu.swift:188-205,
  // SiteContentBlockingToggle.swift:41-47).
  for (const bool blocking : {true, false}) {
    SiteInfo site = Site("insecure");
    site.content_blocking = blocking;
    const MenuSpec menu = BuildSiteMenu(site, !blocking, 0, 0);
    ASSERT_EQ((std::vector<std::string>{"site_settings", "content_blocking",
                                        "-", "show_path", "-", "security"}),
              Ids(menu.items));
    const MenuItem& row = menu.items[1];
    EXPECT_EQ("Content blocking on this site", row.label);
    EXPECT_EQ(blocking, row.checked);
    EXPECT_TRUE(row.enabled);
    EXPECT_TRUE(row.submenu.empty());
    // The path row's tick is its own.
    EXPECT_EQ(!blocking, menu.items[3].checked);
  }
}

}  // namespace
}  // namespace phi_client
