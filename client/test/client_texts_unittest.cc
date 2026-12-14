// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <string>
#include <string_view>

#include "client/i18n.h"
#include "gtest/gtest.h"

// Every text the client puts on the screen, as the catalog says it. Each row
// is a key of i18n/en/client.json, the argument given to {0} (nullptr: none)
// and the English the client showed before the texts became keys (the
// constants of the removed header of the client's texts; spliced texts as their
// old halves joined around the argument). A row with the argument "{0}" checks
// that a name containing a placeholder is not expanded again. The keys are
// Mac's (Resources/Localizable.xcstrings, notes in i18n/notes/client.json)
// where Mac has the sentence; the others start with linux. The English is
// written here, not read from the catalog: this file is the guard that the
// catalog still says what it said.

namespace phi_client::i18n {
namespace {

struct Row {
  const char* key;
  const char* arg;
  const char* english;
};

constexpr Row kRows[] = {
    {"localData.compatibilityAlert.dismissButton", nullptr, "OK"},
    // Mac AccountDataCore.swift:934-943; the
    // title is Mac's sync.core.store.mountFailed with "Mac" -> "device".
    {"linux.sync.core.store.mountFailed", nullptr,
     "This account\u2019s data on this device couldn\u2019t be opened."},
    // Mac DataCoreSyncReport.swift:194-198 and
    // :204-208 with "Mac" -> "device".
    {"linux.sync.core.store.refused", nullptr,
     "This account\u2019s data on this device can\u2019t be used by this "
     "version of Phi."},
    {"linux.sync.core.store.runtimeEnded", nullptr,
     "This account\u2019s data on this device stopped responding."},
    {"sync.core.store.alert.detail", nullptr,
     "Your Spaces, pinned tabs and bookmarks aren\u2019t shown until it can "
     "be opened. Nothing was deleted."},
    {"sync.core.store.retry", nullptr, "Try Again"},
    {"sync.core.store.alert.later", nullptr, "Not Now"},
    // The name of a native Profile made for an
    // account Profile with a blank name, sent to the core (Mac
    // DataCoreSyncSetup.swift:388-391).
    {"sync.core.pairing.newProfileName", nullptr, "Profile"},
    {"app.renameSpaceDialog.cancelButton", nullptr, "Cancel"},
    {"common.editor.saveButton", nullptr, "Save"},
    {"settings.spaces.deleteConfirmation.deleteButton", nullptr, "Delete"},
    {"sidebar.bookmarkContextMenu.deleteAction", nullptr, "Delete"},
    {"sidebar.tabContextMenu.closeTab", nullptr, "Close"},
    {"spaces.closeIncognitoConfirmation.closeButton", nullptr, "Close"},
    {"app.renameSpaceDialog.renameButton", nullptr, "Rename"},
    {"sidebar.tabGroupRenameDialog.saveButton", nullptr, "Save"},
    {"common.bookmarkEditor.newFolder.saveButton", nullptr, "Save"},
    {"sidebar.bookmarkContextMenu.closeOpenTabAction", nullptr, "Close Tab"},
    {"common.quitConfirmation.quitButton", nullptr, "Quit"},
    {"app.changeSpaceProfileConfirmation.confirmButton", nullptr,
     "Change Profile"},
    {"linux.agentAccess.allow", nullptr, "Allow"},
    {"linux.agentAccess.deny", nullptr, "Deny"},
    {"sidebar.tabContextMenu.pinTab", nullptr, "Pin"},
    {"sidebar.tabContextMenu.unpinTab", nullptr, "Unpin"},
    {"sidebar.tabContextMenu.pinSplit", nullptr, "Pin Split"},
    {"sidebar.tabContextMenu.unpinLiveSplit", nullptr, "Unpin Split"},
    {"sidebar.pinnedTabContextMenu.changeIcon", nullptr, "Change Icon\u2026"},
    {"sidebar.pinnedTabContextMenu.editSubmenu", nullptr, "Edit Pinned Tab"},
    {"sidebar.pinnedTabContextMenu.editAction", nullptr, "Edit..."},
    {"linux.pinnedTabContextMenu.replaceSavedUrl", nullptr,
     "Replace Saved URL with Current"},
    {"sidebar.tabContextMenu.duplicateTab", nullptr, "Duplicate"},
    {"sidebar.tabContextMenu.splitWithCurrent", nullptr, "Split with Current"},
    {"sidebar.tabContextMenu.openAsSplit", nullptr, "Open as Split"},
    {"sidebar.tabContextMenu.duplicateSplit", nullptr, "Duplicate Split"},
    {"sidebar.tabContextMenu.copyLeftPaneURL", nullptr, "Copy Left URL"},
    {"sidebar.tabContextMenu.copyRightPaneURL", nullptr, "Copy Right URL"},
    {"sidebar.tabContextMenu.copyTopPaneURL", nullptr, "Copy Top URL"},
    {"sidebar.tabContextMenu.copyBottomPaneURL", nullptr, "Copy Bottom URL"},
    {"sidebar.tabContextMenu.reverseSplitPanes", nullptr, "Reverse Panes"},
    {"sidebar.tabContextMenu.movePaneLeft", nullptr, "Move Focused Pane Left"},
    {"sidebar.tabContextMenu.movePaneRight", nullptr,
     "Move Focused Pane Right"},
    {"sidebar.tabContextMenu.movePaneUp", nullptr, "Move Focused Pane Up"},
    {"sidebar.tabContextMenu.movePaneDown", nullptr, "Move Focused Pane Down"},
    {"sidebar.tabContextMenu.convertToVerticalSplit", nullptr,
     "Convert to Vertical Split"},
    {"sidebar.tabContextMenu.convertToHorizontalSplit", nullptr,
     "Convert to Horizontal Split"},
    {"sidebar.tabContextMenu.removeFromSplit", nullptr, "Remove from Split"},
    {"sidebar.tabContextMenu.closeSplit", nullptr, "Close Split"},
    {"sidebar.tabContextMenu.newTabGroup", nullptr, "New Tab Group"},
    {"sidebar.tabContextMenu.addToGroupSubmenu", nullptr, "Add to Group"},
    {"sidebar.tabContextMenu.moveToGroupSubmenu", nullptr, "Move to Group"},
    {"sidebar.tabContextMenu.moveToNewGroup", nullptr, "Move to New Group"},
    {"sidebar.tabContextMenu.removeFromGroup", nullptr, "Remove from Group"},
    {"sidebar.tabGroupContextMenu.newTabAction", nullptr, "New Tab in Group"},
    {"sidebar.tabGroupContextMenu.renameAction", nullptr, "Rename Group"},
    {"sidebar.tabGroupContextMenu.changeColorSubmenu", nullptr, "Change Color"},
    {"sidebar.tabGroupContextMenu.collapseAction", nullptr, "Collapse Group"},
    {"sidebar.tabGroupContextMenu.expandAction", nullptr, "Expand Group"},
    {"sidebar.tabGroupContextMenu.ungroupAction", nullptr, "Ungroup"},
    {"sidebar.tabGroupContextMenu.closeGroupAction", nullptr, "Close Group"},
    {"sidebar.tabGroupContextMenu.closeTabsAbove", nullptr,
     "Close Tabs Above Group"},
    {"sidebar.tabGroupContextMenu.closeTabsBelow", nullptr,
     "Close Tabs Below Group"},
    {"sidebar.tabGroupRenameDialog.title", nullptr, "Rename Group"},
    {"sidebar.tabGroupRenameDialog.autoNameHint", nullptr,
     "Leave empty to use the auto-generated name."},
    {"sidebar.tabContextMenu.copyTabURL", nullptr, "Copy Link"},
    {"sidebar.tabContextMenu.moveToSpaceSubmenu", nullptr, "Move to Space"},
    {"sidebar.tabContextMenu.closeOtherTabs", nullptr, "Close Other Tabs"},
    {"sidebar.tabContextMenu.closeTabsAbove", nullptr, "Close Tabs Above"},
    {"sidebar.tabContextMenu.closeTabsBelow", nullptr, "Close Tabs Below"},
    {"sidebar.tabContextMenu.addToBookmarks", nullptr, "Add to Bookmark"},
    {"sidebar.tabContextMenu.addSplitToBookmarks", nullptr,
     "Add Split to Bookmark"},
    {"sidebar.tabContextMenu.addSplitToFolder", nullptr, "Add Split to Folder"},
    {"sidebar.tabContextMenu.addToFolder", nullptr, "Add to Folder"},
    {"sidebar.tabContextMenu.addTabToFolder.newFolderAction", nullptr,
     "New Folder"},
    {"sidebar.bookmarkContextMenu.renameAction", nullptr, "Rename..."},
    {"sidebar.bookmarkContextMenu.editSubmenu", nullptr, "Edit Bookmark"},
    {"sidebar.bookmarkContextMenu.editAction", nullptr, "Edit..."},
    {"sidebar.bookmarkContextMenu.openInNewTabAction", nullptr,
     "Open in New Tab"},
    {"sidebar.bookmarkContextMenu.newNestedFolderAction", nullptr,
     "New Nested Folder..."},
    {"common.pinnedTabEditor.editTitle", nullptr, "Edit Pinned Tab"},
    {"common.pinnedTabEditor.editSubtitle", nullptr,
     "Edit the name and address for this pinned tab."},
    {"common.editor.nameField.label", nullptr, "Name"},
    {"common.editor.urlField.label", nullptr, "URL"},
    {"common.pinnedTabEditor.nameField.placeholder", nullptr, "Tab Name"},
    {"common.editor.urlField.placeholder", nullptr, "https://example.com"},
    {"common.bookmarkEditor.editTitle", nullptr, "Edit Bookmark"},
    {"common.bookmarkEditor.editSubtitle", nullptr,
     "Edit the name and address for this bookmark."},
    {"common.bookmarkEditor.nameField.placeholder", nullptr, "Bookmark Name"},
    {"common.bookmarkEditor.folderPicker.label", nullptr, "Folder"},
    {"common.bookmarkEditor.folderPicker.rootFolderName", nullptr,
     "Bookmarks Bar"},
    {"common.bookmarkEditor.folderPicker.newFolderAction", nullptr,
     "New Folder\u2026"},
    {"common.bookmarkEditor.newFolder.subtitle", nullptr,
     "Enter a name for the new folder."},
    {"common.bookmarkEditor.newFolder.nameField.label", nullptr, "Name"},
    {"common.bookmarkFolder.defaultName", nullptr, "Untitled"},
    {"common.bookmarkEditor.newFolder.title", nullptr, "New Folder"},
    {"common.folderEditor.createSubtitle", nullptr,
     "Create a new folder to organize your bookmarks."},
    {"common.bookmarkEditor.newFolder.nameField.placeholder", nullptr,
     "Folder Name"},
    // Mac: BookmarkModel+Sidebar.swift:308-312.
    {"common.bookmarkDeletion.nonEmptyFolderMessage", nullptr,
     "The folder and its contents will be deleted."},
    {"common.tabAreaContextMenu.newTabAction", nullptr, "New Tab"},
    {"common.tabAreaContextMenu.reopenClosedTabAction", nullptr,
     "Reopen Closed Tab"},
    {"app.activeSpaceContextMenu.newSpaceAction", nullptr, "New Space\u2026"},
    {"app.activeSpaceContextMenu.renameSpaceAction", nullptr,
     "Rename Space\u2026"},
    {"app.spacesMenu.changeIcon", nullptr, "Change Icon\u2026"},
    {"linux.tabAreaContextMenu.editTheme", nullptr, "Edit Theme"},
    {"app.activeSpaceContextMenu.deleteSpaceAction", nullptr,
     "Delete Space\u2026"},
    {"common.tabAreaContextMenu.bottomButtonsSubmenu", nullptr,
     "Bottom Buttons"},
    {"common.tabAreaContextMenu.bottomButtons.profile", nullptr, "Profile"},
    {"common.tabAreaContextMenu.bottomButtons.downloads", nullptr, "Downloads"},
    {"common.tabAreaContextMenu.bottomButtons.feedback", nullptr, "Feedback"},
    {"linux.feedback.givenUp", nullptr,
     "Your feedback couldn\u2019t be sent. Phi tried for a week without "
     "success. Please send it again."},
    {"app.spacesMenu.closeActiveIncognitoSpace", nullptr,
     "Close Incognito Space"},
    {"app.activeSpaceContextMenu.profileSubmenuTitle", nullptr,
     "Change Profile"},
    {"notifications.contextMenu.enablePopupAction", nullptr, "Pop up"},
    {"notifications.contextMenu.disablePopupAction", nullptr, "Mute"},
    {"app.spacesMenu.newProfile", nullptr, "New Profile\u2026"},
    {"app.mainMenu.spaces", nullptr, "Spaces"},
    {"app.spacesMenu.changeTheme", nullptr, "Edit Theme\u2026"},
    {"app.spacesMenu.nextSpace", nullptr, "Next Space"},
    {"app.spacesMenu.previousSpace", nullptr, "Previous Space"},
    {"app.spacesMenu.deleteProfile.submenuTitle", nullptr, "Delete Profile"},
    {"app.spacesMenu.deleteProfile.emptyPlaceholder", nullptr,
     "No Profiles to Delete"},
    {"app.spacesMenu.urlRules", nullptr, "URL Rules\u2026"},
    {"profile.menu.downloads", nullptr, "Download List"},
    {"profile.menu.extensions", nullptr, "Manage Extensions"},
    {"profile.menu.signIn", nullptr, "Sign in"},
    {"linux.profiles.deleteConfirmation.message", nullptr,
     "Cookies, history, extensions, and other browser data in this profile "
     "will be permanently removed."},
    {"settings.profiles.deleteFailure.title", nullptr,
     "Couldn't delete profile"},
    {"settings.profiles.deleteFailure.inUseBySpace", nullptr,
     "A Space is using this profile. Delete that Space or change its profile "
     "first."},
    {"settings.profiles.deleteFailure.unknownError", nullptr, "Unknown error"},
    {"app.renameSpaceDialog.title", nullptr, "Rename Space"},
    {"app.renameSpaceDialog.message", nullptr,
     "Enter a new name for this Space."},
    {"common.quitConfirmation.title", nullptr,
     "Are you sure you want to quit Phi?"},
    {"common.quitConfirmation.message", nullptr,
     "Any unsaved changes may be lost."},
    {"spaces.builtIn.incognito.routingTargetName", nullptr, "Incognito"},
    {"spaces.closeIncognitoConfirmation.title", nullptr,
     "This will also close this Incognito Space, are you sure?"},
    {"spaces.closeIncognitoConfirmation.doNotAskAgainCheckbox", nullptr,
     "Do not ask again"},
    {"history.delete.confirmMessage", nullptr, "This action can't be undone."},
    {"linux.agentAccess.title", nullptr, "Agent access request"},
    {"linux.agentAccess.unknownProgram", nullptr, "<unknown program>"},
    {"settings.spaces.deleteConfirmation.message", nullptr,
     "Bookmarks belonging to this Space will also be removed. This action "
     "cannot be undone."},
    {"settings.spaces.deleteConfirmation.spaceScopedMessage", nullptr,
     "Bookmarks and pinned tabs belonging to this Space will also be removed. "
     "This action cannot be undone."},
    {"app.changeSpaceProfileConfirmation.profileScopedMessage", nullptr,
     "This Space's window will be reopened with the new profile and its open "
     "tabs will be reloaded there. Site logins won't carry over. Bookmarks "
     "stay with the Space; pinned tabs will be the new profile's."},
    {"app.changeSpaceProfileConfirmation.spaceScopedMessage", nullptr,
     "This Space's window will be reopened with the new profile and its open "
     "tabs will be reloaded there. Site logins won't carry over. Bookmarks and "
     "pinned tabs stay with the Space."},
    {"app.changeSpaceProfileConfirmation.appScopedMessage", nullptr,
     "This Space's window will be reopened with the new profile and its open "
     "tabs will be reloaded there. Site logins won't carry over. Bookmarks "
     "stay with the Space; pinned tabs remain shared across the app."},
    // Mac: BookmarkModel+Sidebar.swift:302-307, "Delete %@?".
    {"common.bookmarkDeletion.nonEmptyFolderTitle", "Gamma", "Delete Gamma?"},
    {"common.bookmarkDeletion.nonEmptyFolderTitle", "{0}", "Delete {0}?"},
    {"settings.profiles.deleteConfirmation.title", "Gamma",
     "Delete profile \u201cGamma\u201d?"},
    {"settings.profiles.deleteConfirmation.title", "{0}",
     "Delete profile \u201c{0}\u201d?"},
    {"app.changeSpaceProfileConfirmation.title", "Gamma",
     "Change Profile to \u201cGamma\u201d?"},
    {"app.changeSpaceProfileConfirmation.title", "{0}",
     "Change Profile to \u201c{0}\u201d?"},
    {"history.delete.confirmTitle.visits", "12",
     "Delete 12 items from History?"},
    {"history.delete.confirmTitle.visits", "{0}",
     "Delete {0} items from History?"},
    // Mac: NativeHistoryModel.swift:17.
    {"history.delete.confirmTitle.archives", "12", "Delete 12 archived tabs?"},
    {"history.delete.confirmTitle.archives", "{0}",
     "Delete {0} archived tabs?"},
    {"sidebar.tabContextMenu.copyPaneURLAtPosition", "3", "Copy Pane 3 URL"},
    {"sidebar.tabContextMenu.copyPaneURLAtPosition", "{0}",
     "Copy Pane {0} URL"},
    {"app.spacesMenu.deleteProfile.inUseLabel", "Gamma",
     "Gamma \u2014 in use by a Space"},
    {"app.spacesMenu.deleteProfile.inUseLabel", "{0}",
     "{0} \u2014 in use by a Space"},
    // The switch's name is Mac's, DeveloperSettingsView.swift:139.
    {"linux.agentAccess.body", "/usr/bin/agent",
     "A program wants to connect to Phi as an "
     "agent:\n/usr/bin/agent\n\nAllowing turns on \u201cAllow agents to "
     "control Phi (CDP)\u201d in Settings \u25b8 Developer. Any program "
     "running as "
     "you that can read Phi\u2019s profile folder may then open its own agent "
     "Spaces and drive them. Phi cannot tell such programs apart, so this "
     "stays on for every one of them until you turn it off."},
    {"linux.agentAccess.body", "{0}",
     "A program wants to connect to Phi as an agent:\n{0}\n\nAllowing turns on "
     "\u201cAllow agents to control Phi (CDP)\u201d in Settings \u25b8 "
     "Developer. "
     "Any program running as you that can read Phi\u2019s profile folder may "
     "then open its own agent Spaces and drive them. Phi cannot tell such "
     "programs apart, so this stays on for every one of them until you turn it "
     "off."},
    {"settings.spaces.deleteConfirmation.title", "Gamma",
     "Delete \u201cGamma\u201d?"},
    {"settings.spaces.deleteConfirmation.title", "{0}",
     "Delete \u201c{0}\u201d?"},
    {"linux.appMenu.newTab", nullptr, "New Tab"},
    {"linux.appMenu.newWindow", nullptr, "New Window"},
    {"linux.appMenu.newIncognitoWindow", nullptr, "New Incognito Window"},
    {"linux.appMenu.reopenClosedTab", nullptr, "Reopen Closed Tab"},
    // Mac: the menu bar's Tab > Search Tabs (IDS_SEARCH_TABS shown with
    // U+2026 by FixUpWindowsStyleLabel, main_menu_builder.mm:735-737).
    {"linux.appMenu.searchTabs", nullptr, "Search Tabs\u2026"},
    {"linux.appMenu.history", nullptr, "History"},
    // Mac: BookmarkMenuContentBuilder.swift:49-53.
    {"app.bookmarksMenu.addOrEditCurrentTab", nullptr, "Bookmark This Tab..."},
    {"linux.appMenu.downloads", nullptr, "Downloads"},
    {"linux.appMenu.extensions", nullptr, "Extensions"},
    {"linux.appMenu.zoom", nullptr, "Zoom"},
    {"linux.appMenu.print", nullptr, "Print\u2026"},
    {"linux.appMenu.find", nullptr, "Find\u2026"},
    {"linux.appMenu.moreTools", nullptr, "More Tools"},
    {"linux.appMenu.settings", nullptr, "Settings"},
    {"linux.appMenu.about", nullptr, "About Phi"},
    {"linux.appMenu.quit", nullptr, "Quit"},
    {"linux.appMenu.zoomIn", nullptr, "Zoom In"},
    {"linux.appMenu.zoomOut", nullptr, "Zoom Out"},
    {"linux.appMenu.actualSize", nullptr, "Actual Size"},
    {"linux.appMenu.back", nullptr, "Back"},
    {"linux.appMenu.forward", nullptr, "Forward"},
    {"linux.appMenu.recentlyClosed", nullptr, "Recently Closed"},
    {"linux.appMenu.recentlyVisited", nullptr, "Recently Visited"},
    {"linux.appMenu.showFullHistory", nullptr, "Show Full History"},
    {"linux.appMenu.savePageAs", nullptr, "Save Page As\u2026"},
    {"linux.appMenu.taskManager", nullptr, "Task Manager"},
    {"linux.appMenu.viewSource", nullptr, "View Source"},
    {"linux.appMenu.developerTools", nullptr, "Developer Tools"},
    // Mac: WebContentAddressBarMenu.swift:100.
    {"linux.appMenu.manageExtensions", nullptr, "Manage Extensions"},
    {"app.tabMenu.splitWithNewTab", nullptr, "Split with New Tab"},
    {"app.fileMenu.createNewIncognitoSpace", nullptr, "New Incognito Space"},
    {"app.viewMenu.toggleReaderView", nullptr, "Toggle Reader View"},
    {"app.historyMenu.viewArchive", nullptr, "View Archive"},
    {"app.viewMenu.agentAutoview", nullptr, "Agent Autoview"},
    {"tabs.tabGroup.colorName.grey", nullptr, "Grey"},
    {"tabs.tabGroup.colorName.blue", nullptr, "Blue"},
    {"tabs.tabGroup.colorName.red", nullptr, "Red"},
    {"tabs.tabGroup.colorName.yellow", nullptr, "Yellow"},
    {"tabs.tabGroup.colorName.green", nullptr, "Green"},
    {"tabs.tabGroup.colorName.pink", nullptr, "Pink"},
    {"tabs.tabGroup.colorName.purple", nullptr, "Purple"},
    {"tabs.tabGroup.colorName.cyan", nullptr, "Cyan"},
    {"tabs.tabGroup.colorName.orange", nullptr, "Orange"},
    {"history.tab.title", nullptr, "History"},
    {"downloads.all.windowTitle", nullptr, "All Downloads"},
    {"common.newTabPage.incognitoTitle", nullptr, "New Incognito Tab"},
    {"spaces.builtIn.incognito.singleSpaceName", nullptr, "Incognito"},
    {"spaces.builtIn.incognito.numberedName", "2", "Incognito 2"},
    {"spaces.builtIn.incognito.numberedName", "{0}", "Incognito {0}"},
    {"sidebar.addressBar.placeholder", nullptr, "Search or Enter URL"},
    {"linux.agentPill.paused", nullptr, "Agent paused"},
    {"linux.agentPill.working", nullptr, "Agent is working\u2026"},
    {"linux.agentPill.usingTab", nullptr, "An agent is using this tab\u2026"},
    {"linux.agentPill.waiting", nullptr,
     "You have this tab \u2014 the agent is waiting"},
    {"linux.agentPill.codeAgent", nullptr, "Code agent"},
    {"agent.handoffPrompt.message", nullptr,
     "The agent handed control back to you to finish a step \u2014 for "
     "example, signing in."},
    {"notifications.card.runButton", nullptr, "Run"},
    {"browser.readerView.preparing", nullptr, "Preparing Reader View\u2026"},
    {"browser.readerView.noArticleFound", nullptr,
     "No article found on this page"},
    {"browser.readerView.unavailable", nullptr,
     "Reader View is unavailable on this page"},
    {"browser.readerView.untitledArticle", nullptr, "Article"},
    {"tabArchive.toast.viewArchive", nullptr, "View Archive"},
    {"history.archive.deletedSpaceName", "Work", "Work (Deleted)"},
    {"history.archive.deletedSpaceName", "{0}", "{0} (Deleted)"},
    {"settings.profiles.downloadLocation.pickerMessage", nullptr,
     "Choose a download location for this profile."},
    {"settings.developer.skillInstall.missingResourcesError", nullptr,
     "This build doesn\u2019t include the phi-browser skill resources. Rebuild "
     "Phi Browser and try again."},
    {"linux.feedback.noAccountError", nullptr,
     "No account is available for feedback submission."},
    {"linux.feedback.emptyError", nullptr, "Feedback description is empty."},
    {"linux.feedback.saveError", nullptr,
     "The feedback could not be saved on this device."},
    {"linux.feedback.onlyRegularFiles", nullptr,
     "Only regular files can be attached."},
    // Mac CreateSpacePanel.swift:431-433 and FeedbackOutbox.swift:196.
    {"sidebar.createSpace.defaultName", "4", "Space 4"},
    {"linux.feedback.attachmentTooLarge", "big.bin",
     "big.bin is larger than 10 MB."},
};

TEST(ClientTextsTest, EveryTextIsTheEnglishItWas) {
  SetLanguage("en");
  for (const Row& row : kRows) {
    const std::string text =
        row.arg == nullptr ? std::string(T(row.key)) : Tf(row.key, {row.arg});
    EXPECT_EQ(row.english, text) << row.key;
  }
}

TEST(ClientTextsTest, NoRowIsAnUnknownKey) {
  // An unknown key shows itself, so a row whose English is its own key would
  // pass for a missing catalog entry.
  for (const Row& row : kRows) {
    EXPECT_NE(std::string_view(row.key), std::string_view(row.english));
  }
}

struct PairRow {
  const char* key;
  const char* first;
  const char* second;
  const char* english;
};

// Texts with two pieces: the second row of each pair has names that look like
// placeholders and must not be expanded again.
constexpr PairRow kPairRows[] = {
    {"tabs.tabGroup.summaryWithTabCount", "Blue", "3", "Blue \u00b7 3 tabs"},
    {"tabs.tabGroup.summaryWithTabCount", "{1}", "{0}", "{1} \u00b7 {0} tabs"},
    {"linux.agentAccess.program", "Claude Code", "4242",
     "Claude Code (pid 4242)"},
    {"linux.agentAccess.program", "{1}", "{0}", "{1} (pid {0})"},
    {"linux.skillInstall.linkError", "/tmp/x", "No such file or directory",
     "Couldn\u2019t link /tmp/x: No such file or directory"},
    {"linux.skillInstall.linkError", "{1}", "{0}",
     "Couldn\u2019t link {1}: {0}"},
    {"linux.feedback.attachmentError", "a.txt",
     "Only regular files can be attached.",
     "a.txt: Only regular files can be attached."},
    {"linux.feedback.attachmentError", "{1}", "{0}", "{1}: {0}"},
};

TEST(ClientTextsTest, TextsWithTwoPiecesAreTheEnglishTheyWere) {
  SetLanguage("en");
  for (const PairRow& row : kPairRows) {
    EXPECT_EQ(row.english, Tf(row.key, {row.first, row.second})) << row.key;
  }
}

// The harness above has no count: the archive notice is a plural pair.
TEST(ClientTextsTest, AutoArchiveNoticeFollowsTheCount) {
  SetLanguage("en");
  const char* const kBase = "tabArchive.toast.confirmation";
  EXPECT_EQ("1 tab auto archived.", Tn(kBase, 1, {"1"}));
  EXPECT_EQ("0 tabs auto archived.", Tn(kBase, 0, {"0"}));
  EXPECT_EQ("2 tabs auto archived.", Tn(kBase, 2, {"2"}));
  EXPECT_EQ("12 tabs auto archived.", Tn(kBase, 12, {"12"}));
}

TEST(ClientTextsTest, NoPairRowIsAnUnknownKey) {
  for (const PairRow& row : kPairRows) {
    EXPECT_NE(std::string_view(row.key), std::string_view(row.english));
  }
}

}  // namespace
}  // namespace phi_client::i18n
