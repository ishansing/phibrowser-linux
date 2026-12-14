// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The bookmark section's part of PinnedBookmarksUi. Mac: BookmarkModel.swift,
// BookmarkModel+Sidebar.swift (menus, delete, rename),
// BrowserState+Bookmark.swift (open, close),
// SpaceSessionController+Actions.swift:279-325 (Ctrl+D),
// Tab+Sidebar.swift:370-401 (Add to Bookmark, Add to Folder).

#include "client/pinned_bookmarks_ui.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_actions.h"
#include "client/bookmark_tabs.h"
#include "client/i18n.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/pinned_actions.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/trim.h"

namespace phi_client {

namespace {

// How long after a menu's choice the rename starts: the overlay has closed and
// given the keyboard back by then (measured: 0 ms is too early).
constexpr int32_t kRenameDelayMs = 150;

const BookmarkRow* FindRow(const BookmarkSection& section,
                           const std::string& guid) {
  for (const BookmarkRow& row : section.rows) {
    if (row.node.guid == guid) {
      return &row;
    }
  }
  return nullptr;
}

DialogButton Button(const char* id,
                    std::string_view label,
                    bool is_default,
                    bool destructive) {
  DialogButton button;
  button.id = id;
  button.label = std::string(label);
  button.is_default = is_default;
  button.destructive = destructive;
  return button;
}

}  // namespace

void PinnedBookmarksUi::OnBookmarkAction(phi_framework::ShellId shell,
                                         const PageAction& action) {
  const WindowViews* state = Find(shell);
  if (!state || !bookmarks_) {
    return;
  }
  const PinnedActions::Where where = WhereOf(shell);
  if (action.kind == PageActionKind::kBmRootToggle) {
    if (state->bookmarks.shown) {
      bookmarks_->ToggleRoot(where);
      host_.RefreshAllTabs();
    }
    return;
  }
  // Only a row of the section the page was last told of.
  if (!FindRow(state->bookmarks, action.guid)) {
    return;
  }
  // Copied: the calls re-enter.
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  switch (action.kind) {
    case PageActionKind::kBmClick:
      bookmarks_->Click(where, tabs, action.guid);
      // A folder's state is the account's, not this window's.
      host_.RefreshAllTabs();
      break;
    case PageActionKind::kBmMenu:
      OpenBookmarkMenu(shell, action.guid, action.x, action.y);
      break;
    case PageActionKind::kBmRename:
      if (bookmarks_->Rename(where, action.guid, action.text)) {
        host_.RefreshAllTabs();
      }
      break;
    default:
      break;
  }
}

void PinnedBookmarksUi::OpenBookmarkMenu(phi_framework::ShellId shell,
                                         const std::string& guid,
                                         int x,
                                         int y) {
  const WindowViews* state = Find(shell);
  const BookmarkRow* row = state ? FindRow(state->bookmarks, guid) : nullptr;
  if (!row) {
    return;
  }
  MenuSpec menu =
      BuildBookmarkMenu(*row, BookmarkActions::CanReplaceSavedUrl(*row), x, y);
  const int64_t browser = host_.PresentedBrowser(shell);
  host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, browser, guid](const OverlayResult& result) {
        OnBookmarkMenuResult(shell, browser, guid, result);
      });
}

void PinnedBookmarksUi::OnBookmarkMenuResult(phi_framework::ShellId shell,
                                             int64_t browser,
                                             const std::string& guid,
                                             const OverlayResult& result) {
  if (result.kind != OverlayResult::Kind::kChosen) {
    return;
  }
  const WindowViews* state = Find(shell);
  if (!state || !bookmarks_ || host_.PresentedBrowser(shell) != browser) {
    return;
  }
  const BookmarkRow* found = FindRow(state->bookmarks, guid);
  if (!found) {
    return;
  }
  const BookmarkRow row = *found;  // The calls below re-enter.
  const PinnedActions::Where where = WhereOf(shell);
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  const std::string& id = result.id;
  if (id == menu_id::kBookmarkRename) {
    StartInlineRename(shell, guid);
  } else if (id == menu_id::kEditBookmarkItem) {
    OpenBookmarkEditor(shell, browser, row.node);
  } else if (id == menu_id::kReplaceSavedUrl) {
    bookmarks_->ReplaceSavedUrl(where, tabs, guid);
    host_.RefreshAllTabs();
  } else if (id == menu_id::kOpenInNewTab) {
    if (row.node.panes.empty()) {
      bookmarks_->OpenInNewTab(where, guid);
    } else {
      bookmarks_->OpenSplitInNewTab(where, guid);
    }
  } else if (id == menu_id::kConvertSplit) {
    bookmarks_->ConvertSplitLayout(where, tabs, guid);
    host_.RefreshAllTabs();
  } else if (id == menu_id::kCloseTab) {
    // The bookmark's tab, or every pane of its bound split (Mac
    // closeOpenTab, BookmarkModel+Sidebar.swift:199-208).
    if (row.tab != 0) {
      bookmarks_->Close(where, tabs, guid);
    }
  } else if (id == menu_id::kNewNestedFolder) {
    NewFolderWithRename(shell, guid);
  } else if (id == menu_id::kBookmarkDelete) {
    if (bookmarks_->NeedsConfirmation(where, guid)) {
      AskDeleteFolder(shell, browser, guid);
    } else {
      bookmarks_->Delete(where, tabs, guid);
      host_.RefreshAllTabs();
    }
  }
  // kCopyLink and the split's copy items: the page wrote the clipboard in the
  // click itself.
}

void PinnedBookmarksUi::OpenBookmarkEditor(phi_framework::ShellId shell,
                                           int64_t browser,
                                           const BookmarkNode& node) {
  // Mac edit() (BookmarkModel+Sidebar.swift:468-498): the .bookmark mode's
  // texts (EditPinnedTabView.swift:493, :537, :673, :751, :786, :795), the
  // record's title and saved address, shown with phi:// for chrome://
  // (:393-399), and the folder choice of this Space (:976-1063): the root
  // first, then the folders depth first, the bookmark's folder selected.
  EditorSpec editor;
  editor.icon_url = node.url;
  editor.title = std::string(i18n::T("common.bookmarkEditor.editTitle"));
  editor.subtitle = std::string(i18n::T("common.bookmarkEditor.editSubtitle"));
  EditorPane pane;
  pane.name = node.title;
  pane.url = CopyLinkText(node.url);
  pane.name_label = std::string(i18n::T("common.editor.nameField.label"));
  pane.url_label = std::string(i18n::T("common.editor.urlField.label"));
  pane.name_placeholder =
      std::string(i18n::T("common.bookmarkEditor.nameField.placeholder"));
  pane.url_placeholder =
      std::string(i18n::T("common.editor.urlField.placeholder"));
  editor.panes = {pane};
  editor.cancel = std::string(i18n::T("app.renameSpaceDialog.cancelButton"));
  editor.save = std::string(i18n::T("common.editor.saveButton"));
  editor.folder_label =
      std::string(i18n::T("common.bookmarkEditor.folderPicker.label"));
  editor.folders.push_back(
      {"",
       std::string(
           i18n::T("common.bookmarkEditor.folderPicker.rootFolderName")),
       0});
  for (const BookmarkActions::FolderEntry& entry :
       bookmarks_->FolderList(WhereOf(shell))) {
    editor.folders.push_back({entry.guid, entry.title, entry.depth});
  }
  editor.folder = node.parent;
  // Mac's list ends with "New Folder..." and its page (EV:875-946,
  // :1049-1056).
  editor.new_folder = EditorNewFolder{
      std::string(
          i18n::T("common.bookmarkEditor.folderPicker.newFolderAction")),
      std::string(i18n::T("common.bookmarkEditor.newFolder.title")),
      std::string(i18n::T("common.bookmarkEditor.newFolder.subtitle")),
      std::string(i18n::T("common.bookmarkEditor.newFolder.nameField.label")),
      std::string(
          i18n::T("common.bookmarkEditor.newFolder.nameField.placeholder"))};
  const std::string guid = node.guid;
  const std::string opened_in = node.parent;
  host_.Overlay().OpenEditor(
      shell, std::move(editor),
      [this, shell, browser, guid, opened_in](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.panes.size() != 1 || !bookmarks_ ||
            host_.PresentedBrowser(shell) != browser || !Find(shell)) {
          return;
        }
        if (result.new_folder.empty()) {
          bookmarks_->Edit(WhereOf(shell), host_.RawTabs(shell), guid,
                           result.panes[0].name, result.panes[0].url,
                           result.folder, opened_in);
        } else {
          // The new folder's page: Mac validates nothing here (no onValidate
          // is passed, EV:936) and makes the folder, then saves (EV:937-941).
          bookmarks_->EditIntoNewFolder(
              WhereOf(shell), host_.RawTabs(shell), guid, result.panes[0].name,
              result.panes[0].url, result.new_folder, opened_in);
        }
        host_.RefreshAllTabs();
      });
}

void PinnedBookmarksUi::AskDeleteFolder(phi_framework::ShellId shell,
                                        int64_t browser,
                                        const std::string& guid) {
  const WindowViews* state = Find(shell);
  const BookmarkRow* row = state ? FindRow(state->bookmarks, guid) : nullptr;
  if (!row) {
    return;
  }
  DialogSpec dialog;
  dialog.title = i18n::Tf("common.bookmarkDeletion.nonEmptyFolderTitle",
                          {row->node.title});
  dialog.body =
      std::string(i18n::T("common.bookmarkDeletion.nonEmptyFolderMessage"));
  // Mac's default button is Delete (Enter presses it); the page puts the
  // default last.
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("delete", i18n::T("sidebar.bookmarkContextMenu.deleteAction"),
             true, true)};
  // The window's current Space (its sidebar's).
  if (std::optional<std::string> theme = host_.CurrentSpaceTheme(shell)) {
    dialog.theme = std::move(theme);
  }
  host_.Overlay().OpenDialog(
      shell, std::move(dialog),
      [this, shell, browser, guid](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.id != "delete") {
          return;
        }
        if (!Find(shell) || !bookmarks_ ||
            host_.PresentedBrowser(shell) != browser) {
          return;
        }
        const PinnedActions::Where where = WhereOf(shell);
        const std::vector<TabItem> tabs = host_.RawTabs(shell);
        bookmarks_->Delete(where, tabs, guid);
        host_.RefreshAllTabs();
      });
}

void PinnedBookmarksUi::NewFolderWithRename(phi_framework::ShellId shell,
                                            const std::string& parent) {
  if (!Find(shell) || !bookmarks_) {
    return;
  }
  const std::string guid = bookmarks_->NewFolder(
      WhereOf(shell), parent,
      std::string(i18n::T("common.bookmarkFolder.defaultName")));
  if (guid.empty()) {
    return;
  }
  // The row is in the section before the page is told to edit it.
  host_.RefreshAllTabs();
  StartInlineRename(shell, guid);
}

void PinnedBookmarksUi::StartInlineRename(phi_framework::ShellId shell,
                                          const std::string& guid) {
  // From a later task: the menu that was chosen from is still closing and
  // gives the keyboard back to the web content when it is gone, which would
  // undo the focus given below.
  host_.PostTask(&PinnedBookmarksUi::RunRenameTask,
                 new PostedRename{this, shell, guid}, kRenameDelayMs);
}

void PinnedBookmarksUi::RunRenameTask(void* context) {
  std::unique_ptr<PostedRename> posted(static_cast<PostedRename*>(context));
  PinnedBookmarksUi* self = posted->module;
  // Only while the window still shows the row (a guid belongs to one Space's
  // tree): a Space switch or a delete in the meantime leaves nothing pending
  // and the keyboard where it is.
  const WindowViews* state = self->Find(posted->shell);
  if (!state || !FindRow(state->bookmarks, posted->guid)) {
    return;
  }
  // The field is typed into at once (Mac makes it the first responder), so
  // the page document has the keyboard, not the web content the menu came
  // from.
  self->host_.FocusShellPage(posted->shell);
  self->host_.PostToShellPage(posted->shell,
                              MakeBookmarkEditMessage(posted->guid));
}

bool PinnedBookmarksUi::OnBookmarkChoice(phi_framework::ShellId shell,
                                         int64_t browser,
                                         const BookmarkSubject& subject,
                                         const std::string& id) {
  // A split's rows (Mac Tab+Sidebar.swift:324-369, :617-
  // 662): the split the pressed pane is in as it is now, as one bookmark.
  const std::string split_prefix = menu_id::kSplitFolderPrefix;
  const bool split_into = id.rfind(split_prefix, 0) == 0;
  if (id == menu_id::kAddSplitBookmark || split_into ||
      id == menu_id::kNewFolderForSplit) {
    if (!Find(shell) || !bookmarks_ ||
        host_.PresentedBrowser(shell) != browser) {
      return true;
    }
    if (id == menu_id::kNewFolderForSplit) {
      AskNewFolderName(shell, browser, subject, /*split=*/true);
      return true;
    }
    const std::vector<TabSplit> splits = host_.Splits(shell);
    if (const TabSplit* split = FindSplitOfTab(splits, subject.tab)) {
      bookmarks_->AddSplit(
          WhereOf(shell), host_.RawTabs(shell), *split,
          split_into ? id.substr(split_prefix.size()) : std::string());
      host_.RefreshAllTabs();
    }
    return true;
  }
  const std::string prefix = menu_id::kFolderPrefix;
  const bool add = id == menu_id::kAddBookmark;
  const bool into_folder = id.rfind(prefix, 0) == 0;
  const bool new_folder = id == menu_id::kNewFolderForTab;
  if (!add && !into_folder && !new_folder) {
    return false;
  }
  if (!Find(shell) || !bookmarks_ || host_.PresentedBrowser(shell) != browser) {
    return true;
  }
  if (new_folder) {
    AskNewFolderName(shell, browser, subject);
    return true;
  }
  const PinnedActions::Where where = WhereOf(shell);
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  const std::string parent = add ? std::string() : id.substr(prefix.size());
  if (subject.tab != 0) {
    bookmarks_->AddTab(where, tabs, subject.tab, parent);
  } else {
    const FaviconBitmap* icon =
        pinned_ ? pinned_->IconOf(subject.pin_guid) : nullptr;
    bookmarks_->AddPage(where, subject.url, subject.title, parent, icon);
  }
  host_.RefreshAllTabs();
  return true;
}

void PinnedBookmarksUi::AskNewFolderName(phi_framework::ShellId shell,
                                         int64_t browser,
                                         const BookmarkSubject& subject,
                                         bool split) {
  if (!Find(shell)) {
    return;
  }
  DialogSpec dialog;
  dialog.title = std::string(i18n::T("common.bookmarkEditor.newFolder.title"));
  dialog.body = std::string(i18n::T("common.folderEditor.createSubtitle"));
  dialog.buttons = {
      Button("cancel", i18n::T("app.renameSpaceDialog.cancelButton"), false,
             false),
      Button("save", i18n::T("common.bookmarkEditor.newFolder.saveButton"),
             true, false)};
  dialog.field = DialogField{
      std::string(), true,
      std::string(
          i18n::T("common.bookmarkEditor.newFolder.nameField.placeholder"))};
  // The window's current Space (its sidebar's).
  if (std::optional<std::string> theme = host_.CurrentSpaceTheme(shell)) {
    dialog.theme = std::move(theme);
  }
  host_.Overlay().OpenDialog(
      shell, std::move(dialog),
      [this, shell, browser, subject, split](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kButton ||
            result.id != "save") {
          return;
        }
        // Mac: an empty name makes nothing (Tab+Sidebar.swift:580-583).
        const std::string name = TrimSpaces(result.text);
        if (name.empty() || !Find(shell) || !bookmarks_ ||
            host_.PresentedBrowser(shell) != browser) {
          return;
        }
        const PinnedActions::Where where = WhereOf(shell);
        const std::vector<TabItem> tabs = host_.RawTabs(shell);
        if (split) {
          const std::vector<TabSplit> splits = host_.Splits(shell);
          if (const TabSplit* now = FindSplitOfTab(splits, subject.tab)) {
            bookmarks_->AddSplitToNewFolder(where, tabs, *now, name);
          }
        } else if (subject.tab != 0) {
          bookmarks_->AddTabToNewFolder(where, tabs, subject.tab, name);
        } else {
          const FaviconBitmap* icon =
              pinned_ ? pinned_->IconOf(subject.pin_guid) : nullptr;
          bookmarks_->AddPageToNewFolder(where, subject.url, subject.title,
                                         icon, name);
        }
        host_.RefreshAllTabs();
      });
}

void PinnedBookmarksUi::BookmarkActiveTab(phi_framework::ShellId shell,
                                          int64_t window_id) {
  const int64_t browser = host_.PresentedBrowser(shell);
  // Ctrl+D does nothing in a window that shows no bookmarks: Mac asks
  // isIncognito (SpaceSessionController+Actions.swift:283), so an agent Space
  // differs from Mac.
  if (!Find(shell) || !bookmarks_ || browser == 0 ||
      !host_.ShowsPinsAndBookmarks(shell)) {
    return;
  }
  // The page in front of the user is the presented instance's; a key that
  // came with another Browser of the shell is not about it.
  if (window_id != 0 && window_id != browser) {
    return;
  }
  const PinnedActions::Where where = WhereOf(shell);
  const std::vector<TabItem> tabs = host_.RawTabs(shell);
  if (bookmarks_->AddActiveTab(where, tabs, host_.Splits(shell))) {
    host_.RefreshAllTabs();
  }
}

void PinnedBookmarksUi::BookmarkPage(phi_framework::ShellId shell,
                                     const std::string& url,
                                     const std::string& title) {
  // The same guards as BookmarkActiveTab.
  if (!Find(shell) || !bookmarks_ || host_.PresentedBrowser(shell) == 0 ||
      !host_.ShowsPinsAndBookmarks(shell)) {
    return;
  }
  if (bookmarks_->AddPageOnce(WhereOf(shell), url, title)) {
    host_.RefreshAllTabs();
  }
}

}  // namespace phi_client
