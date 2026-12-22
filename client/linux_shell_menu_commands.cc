// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// How the controller runs what a chosen menu row decoded into (client/
// menu_command.h): the menus are modules (AppMenuUi, ContextMenusUi); the
// Space actions their rows reach are in linux_shell_spaces.cc and
// linux_shell_profile_change.cc, the tab operations in
// linux_shell_tab_actions.cc.

#include <cstdint>
#include <memory>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_lock.h"
#include "client/app_menu.h"
#include "client/command_host.h"
#include "client/footer_buttons.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/menu_command.h"
#include "client/menu_specs.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/pinned_tabs.h"
#include "client/shell_json.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

// The active tab carries a mark naming a pinned record or a bookmark (a Peek
// is not a binding). The address bar has the same test (address_panel_ui.cc,
// ActiveTabIsBound).
bool ActiveTabIsBoundToRecord(const TabsSnapshot& tabs) {
  for (const TabItem& tab : tabs.items) {
    if (tab.active) {
      return !tab.tag.empty() && tab.tag.rfind(kPeekMarkerPrefix, 0) != 0;
    }
  }
  return false;
}

// The delay of bookmarks_ui.cc (kRenameDelayMs): the menu the row was chosen
// from is still closing when the row runs.
constexpr int32_t kMenuFocusDelayMs = 150;

}  // namespace

void LinuxShellController::FocusShellPageFor(phi_framework::ShellId shell) {
  overlay_manager_.LendKeyboard(shell);
  host_->FocusShellPage(shell);
}

// static
void LinuxShellController::RunShellFocusTask(void* context) {
  std::unique_ptr<PostedShellFocus> posted(
      static_cast<PostedShellFocus*>(context));
  posted->controller->FocusShellPageFor(posted->shell);
}

// A "Bottom Buttons" row: the other value, at once in every Phi window, and
// stored (Mac toggleButtonVisibility, TabAreaContextMenuHelper.swift:
// 189-193).
void LinuxShellController::ToggleFooterButton(const std::string& row) {
  FooterButtons shown = base_state_.footer_buttons;
  bool& value = row == menu_id::kFooterProfile     ? shown.profile
                : row == menu_id::kFooterDownloads ? shown.downloads
                                                   : shown.feedback;
  value = !value;
  ShowFooterButtons(shown);
  if (store_footer_buttons_) {
    store_footer_buttons_(shown);
  }
}

// --- What a chosen row runs ----------------------------------------------

void LinuxShellController::RunMenuCommand(phi_framework::ShellId shell,
                                          const MenuCommand& command) {
  // Each kind runs as its row did before the command (f479cda:client/
  // linux_shell_menus.cc:245-345, :605-652; e31f62d:client/
  // linux_shell_menus.cc:168-264): the window is looked up only where the row
  // looked it up.
  using Kind = MenuCommand::Kind;
  // The backstop of the agent lock (Mac CommandDispatcher.swift:129-135): a
  // row that should have been grey does nothing.
  if (const Window* window = FindWindow(shell);
      window && AgentLocked(*window) &&
      !AgentLockAllowsMenuCommand(command, window->current_space)) {
    return;
  }
  ThawRestoreRecord("a menu row");  // As quitting_.
  quitting_ = false;  // The user acts again (RequestQuit); Exit sets it anew.
  // A row whose effect is UI in the shell page (the create-Space form, the
  // New Profile box) gives the page the keyboard itself: the
  // press on "..." or on the extensions button hands the keyboard back to
  // the web page (ui/src/app/press-keyboard.ts), and the menu's
  // hiding returns it to the web page (shell ABI rule 31), so the call is
  // made from a later task, after the menu is gone (as
  // PinnedBookmarksUi::StartInlineRename). Rows that open
  // overlay dialogs or act on the web page leave it where it is, as
  // bookmarks_ui.cc and address_panel_ui.cc do for their own UI.
  switch (command.kind) {
    case Kind::kNewSpace:
    case Kind::kNewProfile:
      host_->PostTask(&RunShellFocusTask, new PostedShellFocus{this, shell},
                      kMenuFocusDelayMs);
      break;
    default:
      break;
  }
  switch (command.kind) {
    case Kind::kNewSpace:
      OpenCreateFormIn(shell);
      return;
    case Kind::kSelectSpace:
      SelectSpace(shell, command.space);
      return;
    case Kind::kRenameSpace:
      AskRenameSpace(shell, command.space);
      return;
    case Kind::kChangeIcon:
      // The picker is an overlay item: it takes the keyboard when it opens
      // and gives it back where it was when it closes (shell rules 30, 31).
      icon_picker_.Ask(shell);
      return;
    case Kind::kEditTheme:
      // As the icon picker: the strip is an overlay item that takes the
      // keyboard when it opens and gives it back when it closes.
      icon_picker_.AskTheme(shell);
      return;
    case Kind::kDeleteSpace:
      AskDeleteSpace(shell, command.space);
      return;
    case Kind::kChangeProfile:
      AskChangeProfile(shell, command.space, command.profile);
      return;
    case Kind::kCloseIncognitoSpace:
      AskCloseIncognitoSpace(shell, command.space);
      return;
    case Kind::kNewProfile:
      host_->PostToShellPage(shell, MakeOpenProfileDialogMessage().c_str());
      return;
    case Kind::kDeleteProfile:
      AskDeleteProfile(shell, command.profile);
      return;
    case Kind::kRunExtension:
      extensions_ui_.RunFromMenu(shell, command.browser, command.extension);
      return;
    case Kind::kToggleAgentAutoview:
      ToggleAgentAutoview();
      return;
    case Kind::kToggleFooterButton:
      ToggleFooterButton(command.item);
      return;
    case Kind::kSignIn:
      RequestSignIn();
      return;
    case Kind::kKey:
      // As its shortcut does. The menu's own callback is not a page's key
      // handler, so it may run now, as the other menus' do.
      RunKey(KeyCommand{command.command, 0}, shell, command.browser,
             command.placeholder);
      return;
    case Kind::kChooseProfile:
      host_->PostToShellPage(shell,
                             MakeSpaceProfileMessage(command.profile).c_str());
      return;
    case Kind::kPinTab:
      pinned_bookmarks_.PinTab(shell, command.tab);
      return;
    case Kind::kPinSplit:
      pinned_bookmarks_.PinSplit(shell, command.tab);
      return;
    case Kind::kDuplicateTab:
      DuplicateTab(command.browser, command.tab);
      return;
    case Kind::kNewTabGroup:
      NewTabGroupFor(command.browser, command.tab);
      return;
    case Kind::kSplitWithCurrent:
      SplitWithCurrent(command.browser, command.tab);
      return;
    case Kind::kOpenAsSplit:
      OpenAsSplit(command.browser, command.tab);
      return;
    case Kind::kDuplicateSplit:
      DuplicateSplit(command.browser, command.tab);
      return;
    case Kind::kReverseSplit:
      ReverseSplitOf(command.browser, command.tab);
      return;
    case Kind::kConvertSplit:
      ConvertSplitOf(command.browser, command.tab);
      return;
    case Kind::kRemoveSplit:
      RemoveSplitOf(command.browser, command.tab);
      return;
    case Kind::kMovePaneBack:
      MoveFocusedPaneOf(command.browser, command.tab, -1);
      return;
    case Kind::kMovePaneForward:
      MoveFocusedPaneOf(command.browser, command.tab, 1);
      return;
    case Kind::kAddTabToGroup:
      AddTabToGroupFor(command.browser, command.tab, command.group);
      return;
    case Kind::kMoveTabToNewGroup:
      MoveTabToNewGroupFor(command.browser, command.tab);
      return;
    case Kind::kRemoveTabFromGroup:
      RemoveTabFromGroupFor(command.browser, command.tab);
      return;
    case Kind::kCloseTabs:
      CloseTabsOf(command.browser, command.tabs);
      return;
    case Kind::kUnloadTab:
      UnloadTab(command.browser, command.tab);
      return;
    case Kind::kGroupNewTab:
      NewTabInGroup(command.browser, command.group);
      return;
    case Kind::kGroupRename:
      AskRenameGroup(shell, command.browser, command.group);
      return;
    case Kind::kGroupColor:
      SetGroupColor(command.browser, command.group, command.color);
      return;
    case Kind::kGroupCollapse:
      ToggleGroupCollapsed(command.browser, command.group);
      return;
    case Kind::kGroupUngroup:
      UngroupGroup(command.browser, command.group);
      return;
    case Kind::kGroupClose:
      CloseGroup(command.browser, command.group);
      return;
    case Kind::kMoveTabToSpace:
      MoveTabToSpace(shell, command.tab, command.space);
      return;
    case Kind::kBookmarkRow: {
      PinnedBookmarksUi::BookmarkSubject subject;
      subject.tab = command.tab;
      pinned_bookmarks_.OnBookmarkChoice(shell, command.browser, subject,
                                         command.item);
      return;
    }
    case Kind::kNewTabInWindow:
    case Kind::kReopenClosedTabInWindow: {
      Window* window = FindWindow(shell);
      const int64_t target =
          window ? TargetWindow(*window, window->presented) : 0;
      if (target != 0) {
        command.kind == Kind::kNewTabInWindow ? NewTabIn(target)
                                              : ReopenClosedTabIn(target);
      }
      return;
    }
    case Kind::kNewFolder:
      pinned_bookmarks_.NewFolderWithRename(shell, "");
      return;
    case Kind::kReopenClosedTab:
    case Kind::kOpenVisited:
    case Kind::kOpenInNewTab:
    case Kind::kChromium:
      break;
  }
  // The rows on the Browser the menu was opened on: only while the window
  // still holds it.
  const int64_t browser = command.browser;
  Window* window = FindWindow(shell);
  if (!window || browser == 0 || !HoldsInstance(*window, browser)) {
    return;
  }
  switch (command.kind) {
    case Kind::kReopenClosedTab:
      if (tab_backend_) {
        tab_backend_->OpenRecentlyClosed(browser, command.session);
      }
      return;
    case Kind::kOpenVisited:
      // Mac opens the page with the click's disposition, the current tab for
      // a plain click (history_menu_cocoa_controller.mm:94-129,
      // NavigateParams). From a pinned or bookmark tab the page opens in a
      // new foreground tab and the bound tab stays, as the address bar
      // does.
      if (!tab_backend_) {
        return;
      }
      if (window->presented == browser &&
          ActiveTabIsBoundToRecord(window->tabs.state())) {
        tab_backend_->OpenTab(browser, command.url);
      } else {
        tab_backend_->Navigate(browser, command.url);
      }
      return;
    case Kind::kOpenInNewTab:
      if (tab_backend_) {
        tab_backend_->OpenTab(browser, command.url);
      }
      return;
    case Kind::kChromium:
      if (commands_) {
        // With a Peek shown, Chromium's page commands act on it (Mac
        // BrowserState.swift:4851-4870), resolved again now: a Peek gone
        // meanwhile leaves the page. View Source is Ctrl+U's in a Peek.
        if (const int64_t peek = PageCommandTarget(*window, browser);
            peek != browser) {
          if (command.idc == kIdcViewSource) {
            ViewSourceOfPeek(peek, browser);
            return;
          }
          if (ActsOnReaderPage(command.idc)) {
            commands_->ExecuteChromiumCommand(peek, command.idc);
            return;
          }
        }
        // With the focused tab's reader
        // open, Chromium's page commands act on the reader page, which is
        // what the user sees; the menu's other rows stay on the page.
        const int64_t reader =
            ActsOnReaderPage(command.idc) ? FocusedReader(*window, browser) : 0;
        commands_->ExecuteChromiumCommand(reader != 0 ? reader : browser,
                                          command.idc);
      }
      return;
    case Kind::kNewSpace:
    case Kind::kSelectSpace:
    case Kind::kRenameSpace:
    case Kind::kChangeIcon:
    case Kind::kEditTheme:
    case Kind::kDeleteSpace:
    case Kind::kChangeProfile:
    case Kind::kCloseIncognitoSpace:
    case Kind::kNewProfile:
    case Kind::kDeleteProfile:
    case Kind::kRunExtension:
    case Kind::kKey:
    case Kind::kToggleAgentAutoview:
    case Kind::kToggleFooterButton:
    case Kind::kChooseProfile:
    case Kind::kPinSplit:
    case Kind::kPinTab:
    case Kind::kDuplicateTab:
    case Kind::kNewTabGroup:
    case Kind::kSplitWithCurrent:
    case Kind::kOpenAsSplit:
    case Kind::kDuplicateSplit:
    case Kind::kReverseSplit:
    case Kind::kConvertSplit:
    case Kind::kRemoveSplit:
    case Kind::kMovePaneBack:
    case Kind::kMovePaneForward:
    case Kind::kAddTabToGroup:
    case Kind::kMoveTabToNewGroup:
    case Kind::kRemoveTabFromGroup:
    case Kind::kCloseTabs:
    case Kind::kUnloadTab:
    case Kind::kGroupNewTab:
    case Kind::kGroupRename:
    case Kind::kGroupColor:
    case Kind::kGroupCollapse:
    case Kind::kGroupUngroup:
    case Kind::kGroupClose:
    case Kind::kMoveTabToSpace:
    case Kind::kBookmarkRow:
    case Kind::kNewTabInWindow:
    case Kind::kReopenClosedTabInWindow:
    case Kind::kNewFolder:
    case Kind::kSignIn:
      return;  // Run above.
  }
}

}  // namespace phi_client
