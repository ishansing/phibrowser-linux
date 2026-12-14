// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/app_menu_ui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_lock.h"
#include "client/app_menu.h"
#include "client/build_capabilities.h"
#include "client/command_host.h"
#include "client/extension_list.h"
#include "client/incognito_menus.h"
#include "client/menu_command.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/recent_history.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_backend.h"

namespace phi_client {

AppMenuUi::AppMenuUi(ShellFeatureHost& host) : host_(host) {}

AppMenuUi::WindowMenu* AppMenuUi::Find(phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  return &windows_[shell];
}

void AppMenuUi::OnButtonClick(phi_framework::ShellId shell,
                              const PageAction& action) {
  if (WindowMenu* state = Find(shell)) {
    state->button = {action.x, action.y, action.width, action.height};
  }
  // Performance: 2 below the button, the menu's left edge on its left edge.
  // Balanced (the button is at the web header's right end,
  // `right`): the origin is the button's right edge, and the overlay's page,
  // which knows the menu's width, ends the menu there because it does not fit
  // to the right of it (place.ts), as Windows right-aligns it
  // (phi_shell_window.cc:2980-2991).
  Open(shell, action.right ? action.x + action.width : action.x,
       action.y + action.height + 2);
}

void AppMenuUi::OnProfileButtonClick(phi_framework::ShellId shell,
                                     const PageAction& action) {
  CommandHost* commands = host_.Commands();
  if (!host_.HasWindow(shell) || !commands) {
    return;
  }
  Opened opened;
  opened.browser = host_.PresentedBrowser(shell);
  opened.placeholder = host_.PresentsPlaceholder(shell);
  MenuSpec menu = BuildProfileButtonMenu(
      *commands, opened.browser, action.x, std::max(0, action.y - 5),
      ProfileMenuOffersSignIn(kSupportsAuthentication,
                              host_.ShownFooterButtons().signed_in));
  if (host_.AgentLocked(shell)) {
    DisableAgentLockedAppMenuRows(&menu);  // As the "..." menu.
  }
  host_.Overlay().OpenMenu(shell, std::move(menu),
                           [this, shell, opened](const OverlayResult& result) {
                             OnResult(shell, opened, result);
                           });
}

OverlayRect AppMenuUi::Button(phi_framework::ShellId shell) const {
  const auto it = windows_.find(shell);
  return it == windows_.end() || !host_.HasWindow(shell) ? OverlayRect()
                                                         : it->second.button;
}

void AppMenuUi::SetButton(phi_framework::ShellId shell,
                          const OverlayRect& box) {
  if (WindowMenu* state = Find(shell)) {
    state->button = box;
  }
}

void AppMenuUi::ForgetWindow(phi_framework::ShellId shell) {
  windows_.erase(shell);
}

void AppMenuUi::Open(phi_framework::ShellId shell, int x, int y) {
  CommandHost* commands = host_.Commands();
  if (!host_.HasWindow(shell) || !commands) {
    return;
  }
  Opened opened;
  // The commands act on the presented instance; an empty Phi window has none
  // that shows a page (placeholder mode, as at a key press).
  opened.browser = host_.PresentedBrowser(shell);
  opened.placeholder = host_.PresentsPlaceholder(shell);
  // The Extensions submenu is the list kept for the presented instance
  // (extensions_ui.h), copied before the calls below, which may re-enter; an
  // open menu is not rebuilt.
  const std::vector<ExtensionItem> extensions =
      host_.ExtensionsFor(shell, opened.browser);
  // A window that keeps no profile data lists nothing of the normal profile's
  // history: its closed and visited sections are not read at all.
  const bool keeps_data = host_.KeepsProfileData(shell);
  const bool in_spaces = host_.TakesPartInSpaces(shell);
  // The History submenu's recently closed tabs are read now, as the menu
  // opens (Windows refreshes its History group at open too).
  TabBackend* tabs = host_.Tabs();
  if (tabs && opened.browser != 0 && keeps_data) {
    opened.closed = ParseRecentlyClosed(tabs->SearchTabsJson(opened.browser),
                                        kRecentlyClosedMenuCount);
  }
  // The visited pages come from the shell host's memory: it was asked when
  // the Browser was presented, so the answer is there (rule 42).
  if (opened.browser != 0 && keeps_data) {
    opened.visited = ParseRecentVisited(
        host_.RecentVisitedPagesJson(opened.browser), kRecentVisitedMenuCount);
  }
  // The Spaces submenu: this window's Spaces and the profiles, read now,
  // after the calls above, as before the module (f479cda:client/
  // linux_shell_menus.cc:224-228).
  opened.space = host_.CurrentSpace(shell).id;
  SpacesMenuState spaces;
  if (in_spaces) {
    spaces = {host_.Spaces(shell), opened.space, host_.Profiles()};
  }
  MenuSpec menu = BuildAppMenu(
      *commands, opened.browser, opened.placeholder, x, y, opened.closed,
      opened.visited, spaces, extensions, host_.AgentAutoviewMenu(),
      host_.CanSplitWithNewTab(shell), host_.ReaderViewOn(shell),
      host_.ShownPeek(shell), host_.CurrentLayoutMode());
  if (!in_spaces) {
    DropSpaceRows(&menu);
  }
  if (!keeps_data) {
    DropProfileDataRows(&menu);
  }
  if (!host_.ShowsPinsAndBookmarks(shell)) {
    DropPinAndBookmarkRows(&menu);
  }
  if (IsIncognitoSpaceId(opened.space)) {
    DisableIncognitoSpaceRows(&menu);
  } else if (IsAgentSpaceId(opened.space)) {
    DisableAgentSpaceRows(&menu, host_.AgentLocked(shell));
  }
  if (host_.AgentLocked(shell)) {
    DisableAgentLockedAppMenuRows(&menu);
  }
  host_.Overlay().OpenMenu(shell, std::move(menu),
                           [this, shell, opened](const OverlayResult& result) {
                             OnResult(shell, opened, result);
                           });
}

void AppMenuUi::OnResult(phi_framework::ShellId shell,
                         const Opened& opened,
                         const OverlayResult& result) {
  if (result.kind != OverlayResult::Kind::kChosen || !host_.HasWindow(shell)) {
    return;
  }
  if (const std::optional<MenuCommand> command = Decode(opened, result.id)) {
    host_.RunMenuCommand(shell, *command);
  }
}

std::optional<MenuCommand> AppMenuUi::Decode(const Opened& opened,
                                             const std::string& id) {
  // The Spaces submenu's rows do what the sidebar menu's and the strip
  // overflow menu's rows of the same ids do.
  if (std::optional<MenuCommand> command = SpaceActionRow(id, opened.space)) {
    return command;
  }
  if (std::optional<MenuCommand> command = SpaceListRow(id)) {
    return command;
  }
  MenuCommand command;
  command.browser = opened.browser;
  if (id == menu_id::kNewProfile) {
    // Mac newProfile (AppController+Menu.swift:1144-1147): the name is asked
    // and the profile made, nothing else. The dialog is the page's.
    command.kind = MenuCommand::Kind::kNewProfile;
    return command;
  }
  std::string profile;
  if (ParseDeleteProfileItemId(id, &profile)) {
    command.kind = MenuCommand::Kind::kDeleteProfile;
    command.profile = profile;
    return command;
  }
  // A recently closed row: restored into the instance the menu was used on
  // (the Browser of the Phi window's active Space), only if the menu listed
  // it.
  int64_t session = 0;
  if (ParseClosedTabItemId(id, &session)) {
    for (const ClosedTab& tab : opened.closed) {
      if (tab.session_id == session) {
        command.kind = MenuCommand::Kind::kReopenClosedTab;
        command.session = session;
        return command;
      }
    }
    return std::nullopt;
  }
  // A visited row: the page the menu listed at that place.
  size_t index = 0;
  if (ParseVisitedItemId(id, &index)) {
    if (index >= opened.visited.size()) {
      return std::nullopt;
    }
    command.kind = MenuCommand::Kind::kOpenVisited;
    command.url = opened.visited[index].url;
    return command;
  }
  // An extension's row runs its action.
  std::string extension;
  if (ParseExtensionItemId(id, &extension)) {
    command.kind = MenuCommand::Kind::kRunExtension;
    command.extension = extension;
    return command;
  }
  // Windows phi_app_menu.cc:1257-1260: the extensions page in a new tab (the
  // address bar shows it as phi://extensions).
  if (id == app_menu_id::kManageExtensions) {
    command.kind = MenuCommand::Kind::kOpenInNewTab;
    command.url = "chrome://extensions";
    return command;
  }
  // The access side's: the login page for a guest.
  if (id == app_menu_id::kSignIn) {
    command.kind = MenuCommand::Kind::kSignIn;
    return command;
  }
  // Agent Autoview: a preference, not a command of a page.
  if (id == app_menu_id::kAgentAutoview) {
    command.kind = MenuCommand::Kind::kToggleAgentAutoview;
    return command;
  }
  AppMenuAction action;
  if (!ResolveAppMenuItem(id, &action)) {
    return std::nullopt;
  }
  if (action.kind == AppMenuAction::Kind::kChromium) {
    command.kind = MenuCommand::Kind::kChromium;
    command.idc = action.idc;
    return command;
  }
  // A client command runs as its shortcut does.
  command.kind = MenuCommand::Kind::kKey;
  command.command = action.command;
  command.placeholder = opened.placeholder;
  return command;
}

}  // namespace phi_client
