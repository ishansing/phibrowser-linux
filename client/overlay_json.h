// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OVERLAY_JSON_H_
#define CLIENT_OVERLAY_JSON_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "client/overlay_content.h"
#include "client/overlay_port.h"
#include "client/shell_json.h"

namespace phi_client {

// The messages the client posts to the overlay page (protocol/README.md,
// "Overlay"). Compact JSON; the page's reader is ui/src/overlay/protocol.ts.

// {"v":1,"type":"open","id":..,"kind":"menu","x":..,"y":..,"items":[..]}
// and "over":<the popup's id> for a menu over the extensions popup.
std::string MakeOverlayOpenMenu(uint32_t id,
                                const MenuSpec& menu,
                                uint32_t over = 0);
// {"v":1,"type":"open","id":..,"kind":"dialog",...}
std::string MakeOverlayOpenDialog(uint32_t id, const DialogSpec& dialog);
// {"v":1,"type":"open","id":..,"kind":"input","text":..,"placeholder":..,
//  "x":..,"y":..,"width":..}
std::string MakeOverlayOpenInput(uint32_t id, const InputPanelSpec& panel);
// {"v":1,"type":"open","id":..,"kind":"notice","text":..[,"action":..],
//  "timeout_ms":..,"x":..,"y":..}: x and y are where the notice's top left
// goes, in the client area; "action" is the label of its button, left out
// when it has none.
std::string MakeOverlayOpenNotice(uint32_t id,
                                  const NoticeSpec& notice,
                                  int x,
                                  int y);
// {"v":1,"type":"omnibox_results","id":..,"json":".."}: the framework's
// result set (OnOmniboxResults) as the string it came as; the page reads it.
std::string MakeOverlayOmniboxResults(uint32_t id, const std::string& json);
// How many items the top level array `json` has; 0 for any text that is not
// a JSON array (an object, a string, a cut or unbalanced text).
size_t CountJsonArrayItems(std::string_view json);
// {"v":1,"type":"open","id":..,"kind":"downloads","x":..,"y":..,"json":".."}:
// the rows (DownloadRowsJson) as a string the page reads.
std::string MakeOverlayOpenDownloads(uint32_t id,
                                     const DownloadsPanelSpec& panel);
// {"v":1,"type":"downloads_rows","id":..,"json":".."}: new rows of the open
// popup.
std::string MakeOverlayDownloadsRows(uint32_t id, const std::string& rows_json);
// {"v":1,"type":"open","id":..,"kind":"toasts","x":..,"y":..,"json":".."}:
// the downloads toasts (downloads-ui 02), the rows (DownloadRowsJson) as a
// string the page reads; x and y (of `stack`) are where the stack's top left
// goes, in the client area. The same id again replaces the rows.
std::string MakeOverlayOpenToasts(uint32_t id, const DownloadsPanelSpec& stack);
// {"v":1,"type":"open","id":..,"kind":"extensions","x":..,"y":..,
//  "max_height":..,"json":".."}: the extensions (ExtensionItemsJson) as a
// string the page reads (extensions-ui 04).
std::string MakeOverlayOpenExtensions(uint32_t id,
                                      const ExtensionsPanelSpec& panel);
// {"v":1,"type":"open","id":N,"kind":"icon_picker","x":..,"y":..,
// "selected":".."}: the Space icon picker.
std::string MakeOverlayOpenIconPicker(uint32_t id,
                                      const IconPickerSpec& picker);
// {"v":1,"type":"open","id":N,"kind":"tab_search","hint":"..","json":".."}:
// tab search, its rows as a string the page reads.
std::string MakeOverlayOpenTabSearch(uint32_t id, const TabSearchSpec& search);
// {"v":1,"type":"tab_search_closed","id":N,"item":".."}: the client closed
// the open tab of the row `item`; the page drops that row.
std::string MakeOverlayTabSearchClosed(uint32_t id, const std::string& item);
// {"v":1,"type":"open","id":N,"kind":"theme_picker","x":..,"y":..,
//  "selected":"<theme id>"}
std::string MakeOverlayOpenThemePicker(uint32_t id,
                                       const ThemePickerSpec& picker);
// {"v":1,"type":"open","id":N,"kind":"space_chooser","theme":"..",
//  "items":[{"id":"..","name":"..","icon":"..","theme":"..","current":b}]}
std::string MakeOverlayOpenSpaceChooser(uint32_t id,
                                        const SpaceChooserSpec& chooser);
// {"v":1,"type":"open","id":N,"kind":"feedback","description":"..",
//  "url":".."}: the feedback form.
std::string MakeOverlayOpenFeedbackForm(uint32_t id,
                                        const FeedbackFormSpec& form);
// {"v":1,"type":"open","id":N,"kind":"editor","icon_url":"..","title":"..",
//  "subtitle":"..","panes":[{"name":"..","url":"..","name_label":"..",
//  "url_label":"..","name_placeholder":"..","url_placeholder":"..",
//  "name_required":b,"url_required":b}],"cancel":"..","save":".."}: the
// editor.
std::string MakeOverlayOpenEditor(uint32_t id, const EditorSpec& editor);
// {"v":1,"type":"feedback_attachments","id":N,"attachments":[{"id":"..",
//  "name":"..","image":b,"show":b}],"error":".."}: the form's attachments
// and the text of the alert "Could Not Add Attachment" ("": none).
std::string MakeOverlayFeedbackAttachments(
    uint32_t id,
    const std::vector<FeedbackAttachmentItem>& attachments,
    const std::string& error);
// {"v":1,"type":"feedback_state","id":N,"submitting":b,"error":".."}: the
// open form is submitting (and takes no input), or not; a non-empty `error`
// is shown in its alert.
std::string MakeOverlayFeedbackState(uint32_t id,
                                     bool submitting,
                                     const std::string& error);
// {"v":1,"type":"extensions_site","id":..,"site":"..","certificate":"..",
// "content_blocking":".."}: the open popup's new Website state ("" removes the
// section), its certificate row ("valid", "invalid", "" for none) and its
// content blocking row ("on", "off", "" for none).
std::string MakeOverlayExtensionsSite(uint32_t id,
                                      const std::string& site,
                                      const std::string& certificate = "",
                                      const std::string& content_blocking = "");
// {"v":1,"type":"extensions_list","id":..,"json":".."}: the open popup's new
// list.
std::string MakeOverlayExtensionsList(uint32_t id,
                                      const std::string& items_json);
// {"v":1,"type":"open","id":N,"kind":"fog","x":..,"y":..,"width":..,
//  "height":..,"theme":".."}: the fog over the content area at (x, y) in the
// Phi window's client coordinates.
std::string MakeOverlayOpenFog(uint32_t id,
                               const FogSpec& fog,
                               const OverlayRect& area);
// {"v":1,"type":"open","id":N,"kind":"agent_pill","x":..,"y":..,"width":..,
//  "height":..,"name":"..","mark":"..","caption":"..","error":..,"user":..}:
// the pill of an agent Space; (x, y, width, height) is the content area in
// the client area, which the page places the pill in.
std::string MakeOverlayOpenAgentPill(uint32_t id,
                                     const AgentPillSpec& pill,
                                     const OverlayRect& area);

// {"v":1,"type":"open","id":N,"kind":"handoff_card","x":..,"y":..,"width":..,
// "height":..,"body":".."}: the card of an agent's handoff; (x, y, width,
// height) is the content area in the client area, which the page centres
// the card in.
std::string MakeOverlayOpenHandoffCard(uint32_t id,
                                       const HandoffCardSpec& card,
                                       const OverlayRect& area);
// {"v":1,"type":"open","id":N,"kind":"space_card","x":..,"y":..,"name":"..",
// "profile":"..","index":..,"accent":"..","dark":..}: the Space hover card,
// (x, y) the pointer in the client area (SpaceCardSpec).
std::string MakeOverlayOpenSpaceCard(uint32_t id, const SpaceCardSpec& card);
// {"v":1,"type":"agent_cursor","x":..,"y":..}: the agent's cursor at the
// point (x, y) in the page's CSS pixels from the web area's top left, drawn
// over the open fog. Numbers carry at most three decimals, none
// when zero.
// The group overview: `open` with kind "group_overview",
// the content area and the spec (protocol/README.md, "Overlay").
std::string MakeOverlayOpenGroupOverview(uint32_t id,
                                         const GroupOverviewSpec& overview,
                                         const OverlayRect& area);
std::string MakeOverlayAgentCursor(double x, double y);
// {"v":1,"type":"agent_effect","kind":"..","x":..,"y":..[,"w":..,"h":..]
//  [,"dy":..]}: one input effect over the open fog, at the same points.
std::string MakeOverlayAgentEffect(const AgentEffectSpec& effect);
// {"v":1,"type":"close","id":..}
std::string MakeOverlayClose(uint32_t id);
// {"v":1,"type":"layout","x":..,"y":..}: where the overlay page's own top left
// is in the client area.
std::string MakeOverlayLayout(int x, int y);
// {"v":1,"type":"shell","shell":..}: the Phi window the overlay page belongs
// to, which the page names in its /pageicon paths (multi-profile 07). For an
// incognito window "mode":"incognito" follows: what the page draws over that
// window is dark as the window is (incognito-window 03). With
// `in_incognito_space` (the window's current Space is an Incognito Space)
// "space":"incognito" follows and the page draws dark the same way; it is sent
// again whenever that changes (incognito-space 01b).
std::string MakeOverlayShell(int64_t shell,
                             WindowMode mode,
                             bool in_incognito_space = false);

}  // namespace phi_client

#endif  // CLIENT_OVERLAY_JSON_H_
