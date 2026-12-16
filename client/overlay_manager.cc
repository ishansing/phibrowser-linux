// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/overlay_manager.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_port.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/trim.h"

namespace phi_client {

namespace {

OverlayResult Dismissed(DismissReason reason) {
  OverlayResult result;
  result.kind = OverlayResult::Kind::kDismissed;
  result.reason = reason;
  return result;
}

// Whether the Space chooser lists the row `id`.
bool ListsRow(const SpaceChooserSpec& chooser, const std::string& id) {
  return std::any_of(
      chooser.items.begin(), chooser.items.end(),
      [&](const SpaceChooserItem& item) { return item.id == id; });
}

bool HasItem(const std::vector<MenuItem>& items, const std::string& id) {
  for (const MenuItem& item : items) {
    if (item.separator) {
      continue;
    }
    // An item with a submenu opens it; only the ones inside are chosen.
    if (item.submenu.empty()) {
      if (item.enabled && item.id == id) {
        return true;
      }
    } else if (item.enabled && HasItem(item.submenu, id)) {
      return true;
    }
  }
  return false;
}

}  // namespace

namespace {

// Whether the window `outer` grown by `outer_margin` holds `inner` grown by
// `inner_margin`.
bool Contains(const OverlayRect& outer,
              const OverlayMargin& outer_margin,
              const OverlayRect& inner,
              const OverlayMargin& inner_margin) {
  return outer.x - outer_margin.left <= inner.x - inner_margin.left &&
         outer.y - outer_margin.top <= inner.y - inner_margin.top &&
         outer.x + outer.width + outer_margin.right >=
             inner.x + inner.width + inner_margin.right &&
         outer.y + outer.height + outer_margin.bottom >=
             inner.y + inner.height + inner_margin.bottom;
}

// The bounding box of two rectangles (an overlay window is one rectangle, rule
// 30).
OverlayRect Bounding(const OverlayRect& a, const OverlayRect& b) {
  const int left = std::min(a.x, b.x);
  const int top = std::min(a.y, b.y);
  const int right = std::max(a.x + a.width, b.x + b.width);
  const int bottom = std::max(a.y + a.height, b.y + b.height);
  return {left, top, right - left, bottom - top};
}

}  // namespace

OverlayRect OverlayManager::FullArea() {
  // The host cuts it to the client area and follows its resizes (rule 30).
  return {0, 0, 100000, 100000};
}

// static
bool OverlayManager::FogUp(const Shell& state) {
  return state.fog_id != 0 && state.content_area.width > 0 &&
         state.content_area.height > 0;
}

namespace {

// `part` of `area`: each edge at its share of the area's extent.
OverlayRect PartOf(const OverlayRect& area, const ContentShare& part) {
  const auto at = [](int from, int size, double share) {
    return from + static_cast<int>(std::llround(size * share));
  };
  const int left = at(area.x, area.width, part.left);
  const int top = at(area.y, area.height, part.top);
  const int right = at(area.x, area.width, part.right);
  const int bottom = at(area.y, area.height, part.bottom);
  return {left, top, std::max(0, right - left), std::max(0, bottom - top)};
}

}  // namespace

// static
OverlayRect OverlayManager::FogArea(const Shell& state) {
  return PartOf(state.content_area, state.fog.part);
}

// static
OverlayRect OverlayManager::PillArea(const Shell& state) {
  return PartOf(state.content_area, state.pill.part);
}

// static
bool OverlayManager::CoverTakesKeyboard(const Shell& state) {
  return (FogUp(state) && state.fog.keyboard) || OverviewUp(state);
}

// static
bool OverlayManager::OverviewUp(const Shell& state) {
  return state.overview_id != 0 && state.content_area.width > 0 &&
         state.content_area.height > 0;
}

// static
bool OverlayManager::Covered(const Shell& state) {
  return FogUp(state) || OverviewUp(state);
}

// static
bool OverlayManager::PillUp(const Shell& state) {
  return state.pill_id != 0 && state.content_area.width > 0 &&
         state.content_area.height > 0;
}

// static
OverlayRect OverlayManager::PillRect(const Shell& state) {
  if (state.pill_box.width > 0 && state.pill_box.height > 0) {
    return state.pill_box;
  }
  const OverlayRect area = PillArea(state);
  return {area.x + kPillSide, area.y + area.height - kPillBottom - kPillHeight,
          std::max(1, area.width - 2 * kPillSide), kPillHeight};
}

// static
bool OverlayManager::CardUp(const Shell& state) {
  return state.card_id != 0 && state.content_area.width > 0 &&
         state.content_area.height > 0;
}

// static
OverlayRect OverlayManager::CardRect(const Shell& state) {
  if (state.card_box.width > 0 && state.card_box.height > 0) {
    return state.card_box;
  }
  const OverlayRect& area = state.content_area;
  const int width = std::min(kCardWidth, area.width);
  const int height = std::min(kCardGuessHeight, area.height);
  return {area.x + (area.width - width) / 2,
          area.y + (area.height - height) / 2, width, height};
}

OverlayRect OverlayManager::CardCoverRect(const Shell& state,
                                          OverlayMargin* margin) const {
  const OverlayRect card = CardRect(state);
  if (state.has_modal) {
    return CoverRect(state, card, margin);
  }
  const bool notices = !state.notices.empty();
  const bool toasts = state.toast_count > 0;
  // The card's shadow needs room as the toasts' does.
  *margin = kToastMargin;
  if (!notices && !toasts) {
    return card;
  }
  return Bounding(card, IdleRect(state, notices, toasts));
}

OverlayRect OverlayManager::PillCoverRect(const Shell& state,
                                          OverlayMargin* margin) const {
  const OverlayRect pill = PillRect(state);
  if (state.has_modal) {
    return CoverRect(state, pill, margin);
  }
  const bool notices = !state.notices.empty();
  const bool toasts = state.toast_count > 0;
  *margin = toasts ? kToastMargin : OverlayMargin{};
  if (!notices && !toasts) {
    return pill;
  }
  // With the notices or the toasts up, their bounding box with the pill's.
  return Bounding(pill, IdleRect(state, notices, toasts));
}

OverlayRect OverlayManager::CoverRect(const Shell& state,
                                      const OverlayRect& area,
                                      OverlayMargin* margin) const {
  *margin = OverlayMargin{};
  if (!state.has_modal) {
    // The notices and the toasts sit inside the content area.
    return area;
  }
  const OverlayRect box = ModalRect(state);
  if (box == FullArea()) {
    return box;  // A menu or a dialog covers the client area anyway.
  }
  // One region: the box and the content area together, so that the page stays
  // covered while the box is open.
  const OverlayRect rect = Bounding(area, box);
  const int left = rect.x;
  const int top = rect.y;
  const int right = rect.x + rect.width;
  const int bottom = rect.y + rect.height;
  // The box's shadow where it reaches past that rectangle.
  const OverlayMargin shadow =
      state.modal.kind == Modal::Kind::kInput ? kInputMargin : kPopupMargin;
  const OverlayMargin reach{
      std::max(0, shadow.left - (box.x - left)),
      std::max(0, shadow.top - (box.y - top)),
      std::max(0, shadow.right - (right - (box.x + box.width))),
      std::max(0, shadow.bottom - (bottom - (box.y + box.height)))};
  *margin = ModalMargin(state, rect, reach);
  return rect;
}

OverlayRect OverlayManager::ModalRect(const Shell& state) const {
  if (state.has_modal && state.modal.kind == Modal::Kind::kInput) {
    return InputRect(state.modal.input, state.input_height);
  }
  if (state.has_modal && state.modal.kind == Modal::Kind::kDownloads) {
    return DownloadsRect(state.modal.downloads);
  }
  if (state.has_modal && state.modal.kind == Modal::Kind::kExtensions) {
    // A menu over it takes the client area, the popup drawn in its place.
    // (Present gives the window the client area whenever the popup shows
    // alone; this box serves the cover paths, CoverRect.)
    return state.over_id != 0 ? FullArea()
                              : ExtensionsRect(state.modal.extensions);
  }
  if (state.has_modal && state.modal.kind == Modal::Kind::kIconPicker) {
    return IconPickerRect(state.modal.icon_picker);
  }
  if (state.has_modal && state.modal.kind == Modal::Kind::kThemePicker) {
    return ThemePickerRect(state.modal.theme_picker);
  }
  return FullArea();
}

OverlayRect OverlayManager::DownloadsRect(const DownloadsPanelSpec& panel) {
  // As high as the page draws it (downloads.css): a row of 56 each, or the
  // empty list's 120, and the footer of 33 (Mac DownloadsListView.swift:
  // 12-15,27), at most 317 (Windows' popover) and the room it was given. A
  // press outside this box reaches the page below (rules 43, 45).
  const int rows = static_cast<int>(CountJsonArrayItems(panel.rows_json));
  int height = (rows > 0 ? rows * kDownloadsRowHeight : kDownloadsEmptyHeight) +
               kDownloadsFooterHeight;
  if (panel.fill) {
    height = kDownloadsMaxHeight;
  }
  height = std::min(height, kDownloadsMaxHeight);
  if (panel.max_height > 0) {
    height = std::min(height, panel.max_height);
  }
  return {panel.x, panel.y, kDownloadsWidth, height};
}

OverlayRect OverlayManager::ExtensionsRect(const ExtensionsPanelSpec& panel) {
  // As high as the page draws it (extensions-menu.css): the grid's rows (four
  // at most, it scrolls beyond) or the empty text, between the titles and the
  // Manage Extensions row (Mac ExtensionList.swift:50-56, :75-83, :98-133);
  // at most the room it was given.
  const int count = static_cast<int>(CountJsonArrayItems(panel.items_json));
  const int rows =
      std::min(kExtensionsMaxRows,
               (count + kExtensionsColumns - 1) / kExtensionsColumns);
  const int grid =
      rows > 0 ? rows * kExtensionsCellHeight + (rows - 1) * kExtensionsCellGap
               : kExtensionsEmptyHeight;
  int height = kExtensionsChromeHeight + grid;
  if (!panel.site.empty()) {
    height += kExtensionsSiteHeight;
    if (!panel.certificate.empty()) {
      height += kExtensionsCertificateHeight;
    }
    if (!panel.content_blocking.empty()) {
      height += kExtensionsContentBlockingHeight;
    }
  }
  if (panel.max_height > 0) {
    height = std::min(height, panel.max_height);
  }
  return {panel.x, panel.y, kExtensionsWidth, height};
}

OverlayRect OverlayManager::IconPickerRect(const IconPickerSpec& picker) {
  // A fixed box (Mac IconPicker.swift:511-513); the grid scrolls inside it.
  return {picker.x, picker.y, kIconPickerWidth, kIconPickerHeight};
}

OverlayRect OverlayManager::ThemePickerRect(const ThemePickerSpec& picker) {
  // A fixed box: the page's strip (theme-picker.css) is one row of swatches,
  // as high as its content.
  return {picker.x, picker.y, kThemePickerWidth, kThemePickerHeight};
}

// Mac's shadow, OmniBoxViewController.swift:33-38: blur 50, offset 20 down. A
// blur of 50 reaches 50 from the box, so: sides 50, above 50 - 20, below
// 50 + 20.
const OverlayMargin OverlayManager::kInputMargin{50, 30, 50, 70};

// The popup's shadow, overlay.css --menu-shadow: blur 30, 8 down: sides 30,
// above 30 - 8, below 30 + 8.
const OverlayMargin OverlayManager::kPopupMargin{30, 22, 30, 38};

// Mac's toast shadow, LivingDownloadsListView.swift:351: radius 20, 10 down:
// sides 20, above 20 - 10, below 20 + 10.
const OverlayMargin OverlayManager::kToastMargin{20, 10, 20, 30};

OverlayRect OverlayManager::InputRect(const InputPanelSpec& panel, int height) {
  // The input rectangle is the panel's box: a press outside it (the shadow's
  // margin too) reaches the page below as a real press (rules 43, 45).
  return {panel.x, panel.y, panel.width, height > 0 ? height : kInputRowHeight};
}

OverlayMargin OverlayManager::ModalMargin(const Shell& state,
                                          const OverlayRect& box,
                                          const OverlayMargin& shadow) const {
  // Mac keeps the toasts and the notices seen over the address panel: they
  // live in their own windows (OverlayToastContainer.swift:145-160). Here
  // there is one overlay window, so it reaches out through the margin to the
  // stack with its shadow (kToastMargin) and to the notice strip (no shadow
  // margin: an idle notice has none either).
  OverlayMargin margin = shadow;
  const auto reach = [&margin, &box](const OverlayRect& want) {
    margin.left = std::max(margin.left, box.x - want.x);
    margin.top = std::max(margin.top, box.y - want.y);
    margin.right =
        std::max(margin.right, want.x + want.width - (box.x + box.width));
    margin.bottom =
        std::max(margin.bottom, want.y + want.height - (box.y + box.height));
  };
  if (state.toast_count > 0) {
    const OverlayRect toast = ToastRect(state);
    reach({toast.x - kToastMargin.left, toast.y - kToastMargin.top,
           toast.width + kToastMargin.left + kToastMargin.right,
           toast.height + kToastMargin.top + kToastMargin.bottom});
  }
  if (!state.notices.empty()) {
    reach(NoticeRect(state));
  }
  return margin;
}

OverlayRect OverlayManager::NoticeRect(const Shell& state) const {
  const OverlayRect& area = state.content_area;
  if (area.width <= 0) {
    return {0, 0, kNoticeWidth, kNoticeHeight};
  }
  return {std::max(0, area.x + area.width - kNoticeWidth - kNoticeMargin),
          area.y + kNoticeMargin, kNoticeWidth, kNoticeHeight};
}

OverlayRect OverlayManager::ToastRect(const Shell& state) const {
  const int count = static_cast<int>(state.toast_count);
  const int height = count * kToastHeight + (count - 1) * kToastSpacing;
  const OverlayRect& area = state.content_area;
  if (area.width <= 0) {
    return {0, 0, kToastWidth, height};
  }
  return {std::max(0, area.x + area.width - kToastEdge - kToastWidth),
          std::max(0, area.y + area.height - kToastEdge - height), kToastWidth,
          height};
}

OverlayRect OverlayManager::IdleRect(const Shell& state,
                                     bool notices,
                                     bool toasts) const {
  if (!toasts) {
    return NoticeRect(state);
  }
  const OverlayRect toast = ToastRect(state);
  if (!notices) {
    return toast;
  }
  const OverlayRect notice = NoticeRect(state);
  const int left = std::min(notice.x, toast.x);
  const int top = std::min(notice.y, toast.y);
  const int right = std::max(notice.x + notice.width, toast.x + toast.width);
  const int bottom = std::max(notice.y + notice.height, toast.y + toast.height);
  return {left, top, right - left, bottom - top};
}

std::vector<OverlayRect> OverlayManager::ItemRegions(const Shell& state) const {
  std::vector<OverlayRect> regions;
  if (PillUp(state)) {
    regions.push_back(PillRect(state));
  }
  if (CardUp(state)) {
    regions.push_back(CardRect(state));
  }
  // A strip is one region however many it holds (rule 52 allows 16).
  if (!state.notices.empty()) {
    regions.push_back(NoticeRect(state));
  }
  if (state.toast_count > 0) {
    regions.push_back(ToastRect(state));
  }
  return regions;
}

bool OverlayManager::ShowAs(phi_framework::ShellId shell,
                            Shell& state,
                            const OverlayRect& rect,
                            bool focus,
                            const OverlayMargin& margin,
                            std::optional<std::vector<OverlayRect>> wanted) {
  // One call places the window and sets where it takes the pointer (rule
  // 52): it never passes through a third size on its way. `rect` is
  // where the page takes the pointer, unless `regions` says it takes it in
  // parts of it only. While the fog or the group overview
  // covers the content area the window is the client area whatever opens or
  // closes over it, and only that region changes: a window that moves or
  // changes its size shows the page's last picture once at its new place.
  // Mac shows a menu over the overview in a window of its own and leaves the
  // overview as it is (SideBarOutlineView.swift:403-407).
  const bool cover = Covered(state);
  const OverlayRect window = cover ? FullArea() : rect;
  const OverlayMargin grown = cover ? OverlayMargin{} : margin;
  std::vector<OverlayRect> regions =
      wanted ? std::move(*wanted) : std::vector<OverlayRect>{rect};
  if (state.shown && state.shown_rect == window && state.margin == grown &&
      state.shown_regions == regions && state.shown_focus == focus) {
    return true;
  }
  if (focus && state.shown && !state.shown_focus &&
      !(state.shown_rect == window && state.margin == grown)) {
    // A quiet strip (notices, toasts) becomes a modal item's overlay: hidden
    // first. Shown and grown at once, the page took its own growth for a
    // resize of the Phi window and closed the menu it had just opened
    // (downloads-ui 02, real binary); shown from hidden it does not. A window
    // that keeps its place and size (a cover taking back the keyboard it
    // lent, ReturnKeyboard) only takes the keyboard: a hide would blink.
    port_->Hide(shell);
    state.shown = false;
  }
  if (!port_->Show(shell, window, grown, regions, focus)) {
    return false;
  }
  state.shown = true;
  state.shown_rect = window;
  state.margin = grown;
  state.shown_regions = std::move(regions);
  state.shown_focus = focus;
  return true;
}

uint32_t OverlayManager::OpenMenu(phi_framework::ShellId shell,
                                  MenuSpec menu,
                                  OverlayCallback callback) {
  Shell& state = State(shell);
  if (menu.items.empty() || Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kMenu;
  state.modal.callback = std::move(callback);
  state.modal.menu = std::move(menu);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

uint32_t OverlayManager::OpenInputPanel(phi_framework::ShellId shell,
                                        InputPanelSpec panel,
                                        OverlayCallback callback,
                                        InputPanelChannel channel) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  const OverlayRect box = InputRect(panel, kInputRowHeight);
  if (state.ready &&
      !ShowAs(shell, state, box, true, ModalMargin(state, box, kInputMargin))) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.input_height = kInputRowHeight;
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kInput;
  state.modal.callback = std::move(callback);
  state.modal.input = std::move(panel);
  state.modal.input_channel = std::move(channel);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

uint32_t OverlayManager::OpenDialog(phi_framework::ShellId shell,
                                    DialogSpec dialog,
                                    OverlayCallback callback) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kDialog;
  state.modal.callback = std::move(callback);
  state.modal.dialog = std::move(dialog);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

void OverlayManager::CloseDialog(phi_framework::ShellId shell, uint32_t id) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kDialog ||
      it->second.modal.id != id) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kClosed), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::CloseInputPanel(phi_framework::ShellId shell,
                                     uint32_t id) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !InputPanelOpen(shell) ||
      it->second.modal.id != id) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kClosed), &deliveries);
  Finish(shell, deliveries);
}

uint32_t OverlayManager::OpenDownloads(phi_framework::ShellId shell,
                                       DownloadsPanelSpec panel,
                                       OverlayCallback callback,
                                       DownloadsChannel channel) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  const OverlayRect box = DownloadsRect(panel);
  if (state.ready &&
      !ShowAs(shell, state, box, true, ModalMargin(state, box, kPopupMargin))) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kDownloads;
  state.modal.callback = std::move(callback);
  state.modal.downloads = std::move(panel);
  state.modal.downloads_channel = std::move(channel);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

bool OverlayManager::PostDownloadsRows(phi_framework::ShellId shell,
                                       const std::string& rows_json) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kDownloads) {
    return false;
  }
  Modal& modal = it->second.modal;
  modal.downloads.rows_json = rows_json;
  if (it->second.presented_modal != modal.id) {
    return false;  // It opens with these rows when it is shown.
  }
  const bool posted =
      port_->Post(shell, MakeOverlayDownloadsRows(modal.id, rows_json));
  // The box follows its rows.
  Finish(shell, {});
  return posted;
}

bool OverlayManager::DownloadsOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kDownloads;
}

bool OverlayManager::ClosesLikeMenu(phi_framework::ShellId shell) const {
  return MenuOpen(shell) || InputPanelOpen(shell) || PopupOpen(shell);
}

uint32_t OverlayManager::OpenExtensions(phi_framework::ShellId shell,
                                        ExtensionsPanelSpec panel,
                                        OverlayCallback callback,
                                        ExtensionsChannel channel) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  const OverlayRect box = ExtensionsRect(panel);
  // Alone (no fog, overview or pill), the window is the client area from the
  // start and the box only a region, as Present keeps it.
  const bool alone = !Covered(state) && !PillUp(state);
  if (state.ready) {
    const bool shown = alone ? ShowAs(shell, state, FullArea(), true, {},
                                      std::vector<OverlayRect>{box})
                             : ShowAs(shell, state, box, true,
                                      ModalMargin(state, box, kPopupMargin));
    if (!shown) {
      return 0;
    }
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kExtensions;
  state.modal.callback = std::move(callback);
  state.modal.extensions = std::move(panel);
  state.modal.extensions_channel = std::move(channel);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

bool OverlayManager::PostExtensionsList(phi_framework::ShellId shell,
                                        const std::string& items_json) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kExtensions) {
    return false;
  }
  Modal& modal = it->second.modal;
  modal.extensions.items_json = items_json;
  if (it->second.presented_modal != modal.id) {
    return false;  // It opens with this list when it is shown.
  }
  const bool posted =
      port_->Post(shell, MakeOverlayExtensionsList(modal.id, items_json));
  // The box follows its grid.
  Finish(shell, {});
  return posted;
}

bool OverlayManager::PostExtensionsSite(phi_framework::ShellId shell,
                                        const std::string& site,
                                        const std::string& certificate,
                                        const std::string& content_blocking) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kExtensions) {
    return false;
  }
  Modal& modal = it->second.modal;
  modal.extensions.site = site;
  modal.extensions.certificate = certificate;
  modal.extensions.content_blocking = content_blocking;
  if (it->second.presented_modal != modal.id) {
    return false;  // It opens with this state when it is shown.
  }
  const bool posted = port_->Post(
      shell,
      MakeOverlayExtensionsSite(modal.id, site, certificate, content_blocking));
  // The box follows its rows.
  Finish(shell, {});
  return posted;
}

void OverlayManager::NotifyModalOpening(phi_framework::ShellId shell) {
  // Before the item shows; the handler's framework calls do not touch this
  // manager's state (a std::map keeps `state` valid).
  if (modal_opening_handler_) {
    modal_opening_handler_(shell);
  }
}

void OverlayManager::NotifyModalChanged(phi_framework::ShellId shell) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || it->second.modal_told == it->second.has_modal) {
    return;
  }
  const bool open = it->second.has_modal;
  it->second.modal_told = open;
  if (modal_changed_handler_) {
    modal_changed_handler_(shell, open);
  }
}

void OverlayManager::CloseExtensions(phi_framework::ShellId shell) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kExtensions) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kReplaced), &deliveries);
  Finish(shell, deliveries);
}

uint32_t OverlayManager::OpenMenuOverExtensions(phi_framework::ShellId shell,
                                                MenuSpec menu,
                                                OverlayCallback callback) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || menu.items.empty() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kExtensions) {
    return 0;
  }
  Shell& state = it->second;
  std::vector<Delivery> deliveries;
  EndOverMenu(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.over_id = next_id_++;
  state.over_menu = std::move(menu);
  state.over_callback = std::move(callback);
  const uint32_t id = state.over_id;
  // Shown at once over the popup, never hidden between: the page does not
  // take this growth for a resize (only a menu of its own closes on one).
  Finish(shell, deliveries);
  return id;
}

bool OverlayManager::ExtensionsOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kExtensions;
}

uint32_t OverlayManager::OpenIconPicker(phi_framework::ShellId shell,
                                        IconPickerSpec picker,
                                        OverlayCallback callback) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  const OverlayRect box = IconPickerRect(picker);
  if (state.ready &&
      !ShowAs(shell, state, box, true, ModalMargin(state, box, kPopupMargin))) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kIconPicker;
  state.modal.callback = std::move(callback);
  state.modal.icon_picker = std::move(picker);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

void OverlayManager::CloseIconPicker(phi_framework::ShellId shell) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kIconPicker) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kReplaced), &deliveries);
  Finish(shell, deliveries);
}

uint32_t OverlayManager::OpenThemePicker(phi_framework::ShellId shell,
                                         ThemePickerSpec picker,
                                         OverlayCallback callback) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  const OverlayRect box = ThemePickerRect(picker);
  if (state.ready &&
      !ShowAs(shell, state, box, true, ModalMargin(state, box, kPopupMargin))) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kThemePicker;
  state.modal.callback = std::move(callback);
  state.modal.theme_picker = std::move(picker);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

uint32_t OverlayManager::OpenSpaceChooser(phi_framework::ShellId shell,
                                          SpaceChooserSpec chooser,
                                          OverlayCallback callback) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kSpaceChooser;
  state.modal.callback = std::move(callback);
  state.modal.space_chooser = std::move(chooser);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

uint32_t OverlayManager::OpenTabSearch(phi_framework::ShellId shell,
                                       TabSearchSpec search,
                                       OverlayCallback callback,
                                       TabSearchChannel channel) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  // Over the client area (Mac SSA:258-275); the page places the panel.
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kTabSearch;
  state.modal.callback = std::move(callback);
  state.modal.tab_search = std::move(search);
  state.modal.tab_search_channel = std::move(channel);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

void OverlayManager::CloseTabSearch(phi_framework::ShellId shell) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !TabSearchOpen(shell)) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kClosed), &deliveries);
  Finish(shell, deliveries);
}

bool OverlayManager::TabSearchOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kTabSearch;
}

bool OverlayManager::SpaceChooserOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kSpaceChooser;
}

bool OverlayManager::Blocks(const Shell& state) {
  return state.has_modal && (state.modal.kind == Modal::Kind::kDialog ||
                             state.modal.kind == Modal::Kind::kSpaceChooser ||
                             state.modal.kind == Modal::Kind::kFeedbackForm ||
                             state.modal.kind == Modal::Kind::kEditor);
}

uint32_t OverlayManager::OpenFeedbackForm(phi_framework::ShellId shell,
                                          FeedbackFormSpec form,
                                          OverlayCallback callback,
                                          FeedbackChannel channel) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kFeedbackForm;
  state.modal.callback = std::move(callback);
  state.modal.feedback = std::move(form);
  state.modal.feedback_channel = std::move(channel);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

uint32_t OverlayManager::OpenEditor(phi_framework::ShellId shell,
                                    EditorSpec editor,
                                    OverlayCallback callback) {
  Shell& state = State(shell);
  if (Blocks(state)) {
    return 0;
  }
  NotifyModalOpening(shell);
  if (state.ready && !ShowAs(shell, state, FullArea(), true, {})) {
    return 0;
  }
  std::vector<Delivery> deliveries;
  EndModal(state, Dismissed(DismissReason::kReplaced), &deliveries);
  state.has_modal = true;
  state.modal = Modal();
  state.modal.id = next_id_++;
  state.modal.kind = Modal::Kind::kEditor;
  state.modal.callback = std::move(callback);
  state.modal.editor = std::move(editor);
  const uint32_t id = state.modal.id;
  Finish(shell, deliveries);
  return id;
}

bool OverlayManager::EditorOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kEditor;
}

bool OverlayManager::FeedbackFormOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kFeedbackForm;
}

bool OverlayManager::PostFeedbackState(phi_framework::ShellId shell,
                                       uint32_t id,
                                       bool submitting,
                                       const std::string& error) {
  if (!FeedbackFormOpen(shell) || shells_.at(shell).modal.id != id) {
    return false;
  }
  return port_->Post(shell, MakeOverlayFeedbackState(id, submitting, error));
}

bool OverlayManager::PostFeedbackAttachments(
    phi_framework::ShellId shell,
    uint32_t id,
    const std::vector<FeedbackAttachmentItem>& attachments,
    const std::string& error) {
  if (!FeedbackFormOpen(shell) || shells_.at(shell).modal.id != id) {
    return false;
  }
  return port_->Post(shell,
                     MakeOverlayFeedbackAttachments(id, attachments, error));
}

void OverlayManager::CloseFeedbackForm(phi_framework::ShellId shell,
                                       uint32_t id) {
  if (!FeedbackFormOpen(shell) || shells_.at(shell).modal.id != id) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(shells_.at(shell), Dismissed(DismissReason::kClosed), &deliveries);
  Finish(shell, deliveries);
}

bool OverlayManager::ThemePickerOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kThemePicker;
}

bool OverlayManager::IconPickerOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kIconPicker;
}

void OverlayManager::SetFog(phi_framework::ShellId shell, FogSpec fog) {
  Shell& state = State(shell);
  if (state.fog_id != 0 && state.fog == fog) {
    return;
  }
  if (state.fog_id == 0) {
    state.fog_id = next_id_++;
  }
  state.fog = std::move(fog);
  Finish(shell, {});
}

void OverlayManager::ClearFog(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || it->second.fog_id == 0) {
    return;
  }
  it->second.fog_id = 0;
  it->second.fog = FogSpec();
  it->second.agent_cursor.reset();
  Finish(shell, {});
}

void OverlayManager::SetGroupOverview(phi_framework::ShellId shell,
                                      GroupOverviewSpec overview,
                                      OverviewHandler handler) {
  Shell& state = State(shell);
  state.overview_handler = std::move(handler);
  if (state.overview_id != 0 && state.overview == overview) {
    return;
  }
  if (state.overview_id == 0) {
    state.overview_id = next_id_++;
  }
  state.overview = std::move(overview);
  Finish(shell, {});
}

void OverlayManager::ClearGroupOverview(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || it->second.overview_id == 0) {
    return;
  }
  it->second.overview_id = 0;
  it->second.overview = GroupOverviewSpec();
  it->second.overview_handler = nullptr;
  Finish(shell, {});
}

bool OverlayManager::HasGroupOverview(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.overview_id != 0;
}

void OverlayManager::SetAgentCursor(phi_framework::ShellId shell,
                                    double x,
                                    double y) {
  Shell& state = State(shell);
  if (state.fog_id == 0) {
    return;
  }
  state.agent_cursor = std::make_pair(x, y);
  if (FogUp(state) && state.presented_fog == state.fog_id) {
    port_->Post(shell, MakeOverlayAgentCursor(x, y));
  }
}

void OverlayManager::PlayAgentEffect(phi_framework::ShellId shell,
                                     const AgentEffectSpec& effect) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !FogUp(it->second) ||
      it->second.presented_fog != it->second.fog_id) {
    return;
  }
  port_->Post(shell, MakeOverlayAgentEffect(effect));
}

bool OverlayManager::HasFog(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.fog_id != 0;
}

void OverlayManager::SetAgentPill(phi_framework::ShellId shell,
                                  AgentPillSpec pill,
                                  PillHandler handler) {
  Shell& state = State(shell);
  state.pill_handler = std::move(handler);
  if (state.pill_id != 0 && state.pill == pill) {
    return;
  }
  if (state.pill_id == 0) {
    state.pill_id = next_id_++;
    state.pill_box = OverlayRect();
  }
  state.pill = std::move(pill);
  Finish(shell, {});
}

void OverlayManager::ClearAgentPill(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || it->second.pill_id == 0) {
    return;
  }
  it->second.pill_id = 0;
  it->second.pill = AgentPillSpec();
  it->second.pill_handler = nullptr;
  it->second.pill_box = OverlayRect();
  Finish(shell, {});
}

bool OverlayManager::HasAgentPill(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.pill_id != 0;
}

void OverlayManager::SetHandoffCard(phi_framework::ShellId shell,
                                    HandoffCardSpec card,
                                    CardHandler handler) {
  Shell& state = State(shell);
  state.card_handler = std::move(handler);
  if (state.card_id != 0 && state.card == card) {
    return;
  }
  if (state.card_id == 0) {
    state.card_id = next_id_++;
    state.card_box = OverlayRect();
  }
  state.card = std::move(card);
  Finish(shell, {});
}

void OverlayManager::ClearHandoffCard(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || it->second.card_id == 0) {
    return;
  }
  it->second.card_id = 0;
  it->second.card = HandoffCardSpec();
  it->second.card_handler = nullptr;
  it->second.card_box = OverlayRect();
  Finish(shell, {});
}

bool OverlayManager::HasHandoffCard(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.card_id != 0;
}

void OverlayManager::SetSpaceCard(phi_framework::ShellId shell,
                                  SpaceCardSpec card) {
  Shell& state = State(shell);
  // No card over a modal item (Mac: none while the icon picker is open,
  // SpacesStripView.swift:1563-1566): held until the item closes.
  if (state.has_modal) {
    const bool up = state.space_card_id != 0;
    HoldSpaceCard(state, std::move(card));
    if (up) {
      Finish(shell, {});
    }
    return;
  }
  if (state.space_card_id != 0 && state.space_card == card) {
    return;
  }
  // Another card is another item: the page draws it afresh.
  state.space_card_id = next_id_++;
  state.space_card = std::move(card);
  Finish(shell, {});
}

void OverlayManager::ClearSpaceCard(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() ||
      (it->second.space_card_id == 0 && !it->second.held_space_card)) {
    return;
  }
  std::fprintf(stderr, "[PhiClient] space card hidden\n");
  it->second.held_space_card.reset();
  it->second.space_card_id = 0;
  it->second.space_card = SpaceCardSpec();
  Finish(shell, {});
}

bool OverlayManager::HasSpaceCard(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.space_card_id != 0;
}

void OverlayManager::TakeKeyboard(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.ready || !it->second.shown ||
      !(it->second.has_modal ||
        (CoverTakesKeyboard(it->second) && !it->second.keyboard_lent))) {
    return;
  }
  // The same window and regions with the focus: a shown overlay only takes
  // it (a plain ShowOverlay would make its rectangle the one region again).
  port_->Show(shell, it->second.shown_rect, it->second.margin,
              it->second.shown_regions, true);
}

uint32_t OverlayManager::ShowNotice(phi_framework::ShellId shell,
                                    NoticeSpec notice,
                                    OverlayCallback callback) {
  Shell& state = State(shell);
  const bool toasts = state.toast_count > 0;
  // Over a cover the notice is the cover's (Present): shown first as a quiet
  // strip, the overlay would be hidden and shown again to take the keyboard.
  if (state.ready && !state.has_modal && !Covered(state) &&
      !ShowAs(shell, state, IdleRect(state, true, toasts), false,
              toasts ? kToastMargin : OverlayMargin{})) {
    return 0;
  }
  const uint32_t id = next_id_++;
  state.notices.push_back({id, std::move(notice), std::move(callback)});
  Finish(shell, {});
  return id;
}

void OverlayManager::SetToasts(phi_framework::ShellId shell,
                               const std::string& rows_json,
                               ToastsChannel channel) {
  const size_t count = CountJsonArrayItems(rows_json);
  Shell& state = State(shell);
  if (count == 0) {
    if (state.toast_count == 0) {
      return;
    }
    state.toasts_json.clear();
    state.toast_count = 0;
    state.toasts_id = 0;
    state.toasts_channel = {};
  } else {
    // Changes nothing the page sees: no Finish for it alone.
    state.toasts_channel = std::move(channel);
    if (state.toast_count == count && state.toasts_json == rows_json) {
      return;
    }
    if (state.toasts_id == 0) {
      state.toasts_id = next_id_++;
    }
    state.toasts_json = rows_json;
    state.toast_count = count;
  }
  Finish(shell, {});
}

size_t OverlayManager::ToastCount(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it == shells_.end() ? 0 : it->second.toast_count;
}

void OverlayManager::CloseNotice(phi_framework::ShellId shell, uint32_t id) {
  auto it = shells_.find(shell);
  if (it == shells_.end()) {
    return;
  }
  Shell& state = it->second;
  std::vector<Delivery> deliveries;
  for (size_t i = 0; i < state.notices.size(); ++i) {
    if (state.notices[i].id == id) {
      EndNotice(state, i, Dismissed(DismissReason::kClosed), &deliveries);
      break;
    }
  }
  Finish(shell, deliveries);
}

bool OverlayManager::ModalOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal;
}

bool OverlayManager::MenuOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kMenu;
}

bool OverlayManager::DialogOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && Blocks(it->second);
}

bool OverlayManager::InputPanelOpen(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it != shells_.end() && it->second.has_modal &&
         it->second.modal.kind == Modal::Kind::kInput;
}

size_t OverlayManager::NoticeCount(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it == shells_.end() ? 0 : it->second.notices.size();
}

void OverlayManager::SetContentArea(phi_framework::ShellId shell,
                                    const OverlayRect& area) {
  Shell& state = State(shell);
  if (state.content_area == area) {
    return;
  }
  state.content_area = area;
  std::vector<Delivery> deliveries;
  if (PopupOpen(shell)) {
    // The page cannot see the Phi window resize behind a popup's box: it
    // closes as it did when the page covered the client area.
    EndModal(state, Dismissed(DismissReason::kResize), &deliveries);
  }
  if (!state.notices.empty() || state.has_modal || state.toast_count > 0 ||
      state.fog_id != 0 || state.pill_id != 0 || state.card_id != 0 ||
      state.overview_id != 0 || !deliveries.empty()) {
    Finish(shell, deliveries);
  }
}

OverlayRect OverlayManager::ContentArea(phi_framework::ShellId shell) const {
  auto it = shells_.find(shell);
  return it == shells_.end() ? OverlayRect() : it->second.content_area;
}

void OverlayManager::OnOverlayReady(phi_framework::ShellId shell) {
  Shell& state = State(shell);
  // A page that has just loaded knows nothing and is not shown.
  state.ready = true;
  state.shown = false;
  state.has_layout = false;
  state.presented_modal = 0;
  state.presented_over = 0;
  state.presented_notices.clear();
  state.presented_toasts.clear();
  state.presented_fog = 0;
  state.presented_pill = 0;
  state.presented_card = 0;
  state.presented_overview = 0;
  state.presented_space_card = 0;
  state.space_card_fading = 0;
  Finish(shell, {});
}

bool OverlayManager::PostOmniboxResults(phi_framework::ShellId shell,
                                        const std::string& json) {
  const auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.has_modal ||
      it->second.modal.kind != Modal::Kind::kInput ||
      it->second.presented_modal != it->second.modal.id) {
    return false;
  }
  return port_->Post(shell,
                     MakeOverlayOmniboxResults(it->second.modal.id, json));
}

void OverlayManager::OnOverlayMessage(phi_framework::ShellId shell,
                                      std::string_view json) {
  auto it = shells_.find(shell);
  OverlayPageMessage message;
  if (it == shells_.end() || !ParseOverlayPageMessage(json, &message)) {
    return;
  }
  Shell& state = it->second;
  const auto id = static_cast<uint32_t>(message.id);
  if (message.type == OverlayPageMessage::Type::kSpaceCardGone) {
    // The page has drawn a picture without the card: the overlay may hide.
    if (state.space_card_fading != 0 && state.space_card_fading == id) {
      state.space_card_fading = 0;
      Finish(shell, {});
    }
    return;
  }
  std::vector<Delivery> deliveries;
  if (state.pill_id != 0 && state.pill_id == id) {
    if (message.type == OverlayPageMessage::Type::kPillBox) {
      const OverlayRect box{message.x, message.y, message.width,
                            message.height};
      if (box != state.pill_box) {
        state.pill_box = box;
        Finish(shell, {});
      }
    } else if (message.type == OverlayPageMessage::Type::kButton &&
               (message.name == "take_control" || message.name == "hand_back" ||
                message.name == "finish") &&
               state.pill_handler) {
      // A copy (ADR 0001): the handler may set or clear the pill.
      const PillHandler handler = state.pill_handler;
      handler(shell, message.name);
    }
    return;
  }
  if (state.overview_id != 0 && state.overview_id == id) {
    using Type = OverlayPageMessage::Type;
    std::optional<OverviewAnswer> answer;
    int32_t tab = 0;
    std::string text;
    if (message.type == Type::kButton && message.name == "close") {
      answer = OverviewAnswer::kClose;
    } else if (message.type == Type::kButton && message.name == "new_tab") {
      answer = OverviewAnswer::kNewTab;
    } else if (message.type == Type::kOverviewCard &&
               (message.name == "select" || message.name == "close")) {
      answer = message.name == "select" ? OverviewAnswer::kSelect
                                        : OverviewAnswer::kCloseTab;
      tab = message.tab;
    } else if (message.type == Type::kOverviewTitle &&
               (message.name == "draft" || message.name == "commit")) {
      answer = message.name == "draft" ? OverviewAnswer::kDraftTitle
                                       : OverviewAnswer::kCommitTitle;
      text = message.text;
    } else if (message.type == Type::kOverviewColor) {
      answer = OverviewAnswer::kColor;
      text = message.name;
    }
    if (answer && state.overview_handler) {
      // A copy (ADR 0001): the handler may set or clear the overview.
      const OverviewHandler handler = state.overview_handler;
      handler(shell, *answer, tab, text);
    }
    return;
  }
  if (state.card_id != 0 && state.card_id == id) {
    // The card's box comes as the pill's does (pill_box: the box of a
    // non-modal agent item, named by its id).
    if (message.type == OverlayPageMessage::Type::kPillBox) {
      const OverlayRect box{message.x, message.y, message.width,
                            message.height};
      if (box != state.card_box) {
        state.card_box = box;
        Finish(shell, {});
      }
    } else if (message.type == OverlayPageMessage::Type::kButton &&
               (message.name == "switch" || message.name == "later") &&
               state.card_handler) {
      // A copy (ADR 0001): the handler clears the card.
      const CardHandler handler = state.card_handler;
      handler(shell, message.name);
    }
    return;
  }
  if (message.type == OverlayPageMessage::Type::kNoticeClosed) {
    OverlayResult result;
    if (message.name == "timeout") {
      result = Dismissed(DismissReason::kTimeout);
    } else if (message.name == "button") {
      result = Dismissed(DismissReason::kCloseButton);
    } else if (message.name == "action") {
      result.kind = OverlayResult::Kind::kButton;
      result.id = kNoticeActionId;
    } else {
      return;
    }
    for (size_t i = 0; i < state.notices.size(); ++i) {
      if (state.notices[i].id == id) {
        // A notice with no button has no action to answer with.
        if (result.kind != OverlayResult::Kind::kButton ||
            !state.notices[i].spec.action.empty()) {
          EndNotice(state, i, std::move(result), &deliveries);
        }
        break;
      }
    }
  } else if (message.type == OverlayPageMessage::Type::kToastClosed) {
    if (state.toasts_id != 0 && state.toasts_id == id &&
        state.toasts_channel.on_closed &&
        (message.name == "timeout" || message.name == "dismiss")) {
      // A copy (ADR 0001): the handler may set the toasts again, which
      // replaces the stored channel.
      const ToastHandler handler = state.toasts_channel.on_closed;
      handler(shell, message.download);
    }
    return;
  } else if (message.type == OverlayPageMessage::Type::kDownloadAction &&
             state.toasts_id != 0 && state.toasts_id == id) {
    if (state.toasts_channel.on_action) {
      // A copy (ADR 0001): as the toast handler's.
      const DownloadsHandler handler = state.toasts_channel.on_action;
      handler(shell, message.download, message.name);
    }
    return;
  } else if (state.over_id != 0 && state.over_id == id) {
    // The menu over the popup: an item, Escape or a press on the popup's
    // box ("outside") end it; the popup stays (Mac ExtensionList.swift:
    // 634-638 dismisses the popover from an item only, and the caller does
    // that). A press on the web page ("page": the page's backdrop away from
    // the popup's box, since the overlay covers the client area) ends both
    // as OnOutsidePress does.
    if (message.type == OverlayPageMessage::Type::kChoose &&
        HasItem(state.over_menu.items, message.name)) {
      OverlayResult result;
      result.kind = OverlayResult::Kind::kChosen;
      result.id = message.name;
      EndOverMenu(state, result, &deliveries);
    } else if (message.type == OverlayPageMessage::Type::kDismiss &&
               message.name == "page") {
      // The menu exists only over the popup, the modal item: EndModal ends
      // the menu first, then the popup.
      EndModal(state, Dismissed(DismissReason::kOutsideClick), &deliveries);
    } else if (message.type == OverlayPageMessage::Type::kDismiss &&
               (message.name == "escape" || message.name == "outside")) {
      EndOverMenu(
          state,
          Dismissed(message.name == "escape" ? DismissReason::kEscape
                                             : DismissReason::kOutsideClick),
          &deliveries);
    }
  } else if (state.has_modal && state.modal.id == id) {
    const bool menu = state.modal.kind == Modal::Kind::kMenu;
    const bool input = state.modal.kind == Modal::Kind::kInput;
    const bool downloads = state.modal.kind == Modal::Kind::kDownloads;
    const bool extensions = state.modal.kind == Modal::Kind::kExtensions;
    const bool icon_picker = state.modal.kind == Modal::Kind::kIconPicker;
    const bool theme_picker = state.modal.kind == Modal::Kind::kThemePicker;
    const bool chooser = state.modal.kind == Modal::Kind::kSpaceChooser;
    const bool tab_search = state.modal.kind == Modal::Kind::kTabSearch;
    const bool feedback = state.modal.kind == Modal::Kind::kFeedbackForm;
    const bool editor = state.modal.kind == Modal::Kind::kEditor;
    switch (message.type) {
      case OverlayPageMessage::Type::kChoose:
        if (tab_search) {
          // A row's run; the item stays (the opener closes it).
          if (state.modal.tab_search_channel.on_run) {
            // A copy (ADR 0001): the handler closes its own item.
            const TabSearchHandler handler =
                state.modal.tab_search_channel.on_run;
            handler(shell, message.name);
          }
          break;
        }
        if ((menu && HasItem(state.modal.menu.items, message.name)) ||
            (icon_picker && IsSpaceIconValue(message.name)) ||
            (theme_picker && IsBuiltInThemeId(message.name)) ||
            (chooser && ListsRow(state.modal.space_chooser, message.name))) {
          OverlayResult result;
          result.kind = OverlayResult::Kind::kChosen;
          result.id = message.name;
          EndModal(state, result, &deliveries);
        }
        break;
      case OverlayPageMessage::Type::kTabSearchClose:
        if (tab_search && state.modal.tab_search_channel.on_close) {
          // A copy (ADR 0001): the handler may end this item or the shell.
          const TabSearchCloseHandler handler =
              state.modal.tab_search_channel.on_close;
          const bool closed = handler(shell, message.name);
          // Told only while the same item is still there.
          const auto after = shells_.find(shell);
          if (closed && after != shells_.end() && after->second.has_modal &&
              after->second.modal.id == id &&
              after->second.modal.kind == Modal::Kind::kTabSearch &&
              after->second.presented_modal == id) {
            port_->Post(shell, MakeOverlayTabSearchClosed(id, message.name));
          }
        }
        break;
      case OverlayPageMessage::Type::kButton:
        if (icon_picker) {
          // The pinned cell's picker has a reset button; the Space's has
          // none, and drops the message.
          if (state.modal.icon_picker.reset && message.name == "reset") {
            OverlayResult result;
            result.kind = OverlayResult::Kind::kButton;
            result.id = message.name;
            EndModal(state, result, &deliveries);
          }
        } else if (downloads || extensions) {
          // The popup's one way on: the downloads footer, Manage Extensions.
          if (message.name == (downloads ? "page" : "manage")) {
            OverlayResult result;
            result.kind = OverlayResult::Kind::kButton;
            result.id = message.name;
            EndModal(state, result, &deliveries);
          }
        } else if (input) {
          if (message.name == "submit" && message.has_text) {
            OverlayResult result;
            result.kind = OverlayResult::Kind::kButton;
            result.id = message.name;
            result.text = message.text;
            result.line = message.line;
            result.switch_tab = message.switch_tab;
            result.keyword = message.keyword;
            result.site = message.site;
            EndModal(state, result, &deliveries);
          }
        } else if (editor) {
          // Save, with one text per pane; nothing else answers it.
          // With a folder choice, one of its entries.
          const std::vector<EditorFolder>& folders = state.modal.editor.folders;
          const bool folder_ok =
              folders.empty() || (message.has_folder &&
                                  std::any_of(folders.begin(), folders.end(),
                                              [&](const EditorFolder& f) {
                                                return f.id == message.folder;
                                              }));
          // A new folder's name only from an editor that has the entry, and
          // not blank.
          const bool new_folder_ok =
              !message.has_new_folder ||
              (state.modal.editor.new_folder && !folders.empty() &&
               !TrimSpaces(message.new_folder).empty());
          if (message.name == "save" && message.has_panes &&
              message.panes.size() == state.modal.editor.panes.size() &&
              folder_ok && new_folder_ok) {
            OverlayResult result;
            result.kind = OverlayResult::Kind::kButton;
            result.id = message.name;
            result.panes = message.panes;
            if (!folders.empty()) {
              result.folder = message.folder;
              result.new_folder = message.new_folder;
            }
            EndModal(state, result, &deliveries);
          }
        } else if (!menu && !chooser && !feedback) {
          const DialogSpec& dialog = state.modal.dialog;
          const bool known = std::any_of(
              dialog.buttons.begin(), dialog.buttons.end(),
              [&](const DialogButton& b) { return b.id == message.name; });
          if (known) {
            OverlayResult result;
            result.kind = OverlayResult::Kind::kButton;
            result.id = message.name;
            if (dialog.field && message.has_text) {
              result.text = message.text;
            }
            result.checked = dialog.checkbox && message.checked;
            EndModal(state, result, &deliveries);
          }
        }
        break;
      case OverlayPageMessage::Type::kDismiss:
        // A click outside closes a menu only: a dialog is modal.
        if (message.name == "escape") {
          EndModal(state, Dismissed(DismissReason::kEscape), &deliveries);
        } else if (message.name == "outside" &&
                   (menu || chooser || tab_search ||
                    (FogUp(state) && (input || downloads || extensions ||
                                      icon_picker || theme_picker)))) {
          // A menu's or the Space chooser's backdrop (Mac SpaceChooserView.
          // swift:66-69); for the input panel and the popups, a press
          // on the fog around their box (SetFog): the press reaches nothing
          // else, so the page reports it.
          EndModal(state, Dismissed(DismissReason::kOutsideClick), &deliveries);
        } else if (message.name == "key" &&
                   (input || downloads || tab_search)) {
          // Ctrl+W or Ctrl+L typed in the panel itself; Ctrl+J in the popup;
          // Ctrl+Shift+A in tab search.
          EndModal(state, Dismissed(DismissReason::kKey), &deliveries);
        } else if (message.name == "resize" && menu) {
          EndModal(state, Dismissed(DismissReason::kResize), &deliveries);
        }
        break;
      case OverlayPageMessage::Type::kOmniboxQuery:
      case OverlayPageMessage::Type::kOmniboxStop:
      case OverlayPageMessage::Type::kOmniboxDelete:
        // The input panel's own business; it stays open.
        if (input && state.modal.input_channel.on_request) {
          OmniboxRequest request;
          request.kind =
              message.type == OverlayPageMessage::Type::kOmniboxQuery
                  ? OmniboxRequest::Kind::kQuery
              : message.type == OverlayPageMessage::Type::kOmniboxStop
                  ? OmniboxRequest::Kind::kStop
                  : OmniboxRequest::Kind::kDelete;
          request.text = message.text;
          request.prevent_inline = message.prevent_inline;
          request.line = message.line;
          // A copy (ADR 0001): the handler may close or replace its own
          // item, which destroys the stored channel.
          const OmniboxHandler handler = state.modal.input_channel.on_request;
          handler(shell, request);
        }
        break;
      case OverlayPageMessage::Type::kInputSize:
        // The panel's box is this high now: the overlay follows it.
        if (input && message.height > 0 &&
            message.height != state.input_height) {
          state.input_height = message.height;
          Finish(shell, deliveries);
          return;
        }
        break;
      case OverlayPageMessage::Type::kFeedback:
        // The form's business; it stays open.
        if (feedback && state.modal.feedback_channel.on_message) {
          // A copy (ADR 0001): as the input panel's.
          const FeedbackHandler handler =
              state.modal.feedback_channel.on_message;
          handler(shell, FeedbackSaid{message.name, message.text, message.url,
                                      message.attachment, message.data});
        }
        break;
      case OverlayPageMessage::Type::kDownloadAction:
        // The popup's business; it stays open.
        if (downloads && state.modal.downloads_channel.on_action) {
          // A copy (ADR 0001): as the input panel's.
          const DownloadsHandler handler =
              state.modal.downloads_channel.on_action;
          handler(shell, message.download, message.name);
        }
        break;
      case OverlayPageMessage::Type::kExtensionPin:
        // The popup's business; it stays open.
        if (extensions && state.modal.extensions_channel.on_pin) {
          // A copy (ADR 0001): as the input panel's.
          const ExtensionPinHandler handler =
              state.modal.extensions_channel.on_pin;
          handler(shell, message.name, message.pinned);
        }
        break;
      case OverlayPageMessage::Type::kExtensionAction:
      case OverlayPageMessage::Type::kExtensionContext:
        if (extensions && state.modal.extensions_channel.on_press) {
          // A copy (ADR 0001): a left click closes the popup inside the
          // handler.
          const ExtensionPressHandler handler =
              state.modal.extensions_channel.on_press;
          handler(shell, message.name, message.x, message.y,
                  message.type == OverlayPageMessage::Type::kExtensionAction);
        }
        break;
      case OverlayPageMessage::Type::kSiteSettings:
        // The popup's business; it stays open until the handler closes it.
        if (extensions && state.modal.extensions_channel.on_site_settings) {
          // A copy (ADR 0001): the handler opens a menu over the popup.
          const SiteSettingsHandler handler =
              state.modal.extensions_channel.on_site_settings;
          handler(shell, message.x, message.y);
        }
        break;
      case OverlayPageMessage::Type::kSiteCertificate:
        // The popup's business; it stays open until the handler closes it.
        if (extensions && state.modal.extensions_channel.on_site_certificate) {
          // A copy (ADR 0001): the handler closes the popup.
          const SiteCertificateHandler handler =
              state.modal.extensions_channel.on_site_certificate;
          handler(shell);
        }
        break;
      case OverlayPageMessage::Type::kSiteContentBlocking:
        // The popup's business; it stays open.
        if (extensions &&
            state.modal.extensions_channel.on_site_content_blocking) {
          // A copy (ADR 0001): the handler calls out.
          const SiteContentBlockingHandler handler =
              state.modal.extensions_channel.on_site_content_blocking;
          handler(shell);
        }
        break;
      case OverlayPageMessage::Type::kPillBox:
        // Tab search's panel: where the overlay takes the pointer.
        if (tab_search) {
          const OverlayRect box{message.x, message.y, message.width,
                                message.height};
          if (box != state.modal.tab_search_box) {
            state.modal.tab_search_box = box;
            Finish(shell, deliveries);
            return;
          }
        }
        break;
      case OverlayPageMessage::Type::kNoticeClosed:
      case OverlayPageMessage::Type::kToastClosed:
      case OverlayPageMessage::Type::kOverviewCard:
      case OverlayPageMessage::Type::kOverviewTitle:
      case OverlayPageMessage::Type::kOverviewColor:
      case OverlayPageMessage::Type::kSpaceCardGone:
        break;
    }
  }
  Finish(shell, deliveries);
}

void OverlayManager::OnOverlayDismissed(phi_framework::ShellId shell,
                                        int32_t reason) {
  auto it = shells_.find(shell);
  if (it == shells_.end()) {
    return;
  }
  Shell& state = it->second;
  // The framework hid it: no Hide, and what the page knew is gone.
  state.shown = false;
  state.has_layout = false;
  state.presented_modal = 0;
  state.presented_over = 0;
  state.presented_notices.clear();
  state.presented_toasts.clear();
  state.presented_fog = 0;
  state.presented_pill = 0;
  state.presented_card = 0;
  state.presented_space_card = 0;
  state.space_card_fading = 0;
  // The card belongs to a pointer resting on the strip; the page that drew
  // it is gone.
  state.space_card_id = 0;
  state.space_card = SpaceCardSpec();
  state.held_space_card.reset();
  std::vector<Delivery> deliveries;
  if (reason == phi_framework::kOverlayDismissedShellClosing) {
    EndAll(state, DismissReason::kWindowClosing, &deliveries);
  } else {
    state.ready = false;
    EndAll(state, DismissReason::kPageReloaded, &deliveries);
  }
  Finish(shell, deliveries);
}

void OverlayManager::OnShellDeactivated(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !ClosesLikeMenu(shell)) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kDeactivated), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::OnShellActivated(phi_framework::ShellId shell) {
  // A modal item or the fog gets the keyboard it could not take before.
  TakeKeyboard(shell);
}

void OverlayManager::LendKeyboard(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end()) {
    return;
  }
  Shell& state = it->second;
  if (!state.ready || !state.shown || !state.shown_focus || state.has_modal ||
      !Covered(state)) {
    return;
  }
  // Mac makes the sidebar's field the first responder with the overview up
  // (BookmarkCellView.swift:911-928). The framework keeps the keyboard in a
  // shown overlay that took it until the overlay hides (rule 31), so it is
  // hidden and shown again, in this one task, in the same window and
  // regions without the keyboard: no layout and no resize for the page. The
  // hide hands the keyboard back to where the overlay took it from (rule
  // 31); the caller's FocusShellPage, in the same task, moves it on to the
  // shell page.
  port_->Hide(shell);
  state.shown = false;
  if (!port_->Show(shell, state.shown_rect, state.margin, state.shown_regions,
                   false)) {
    // As in Present: the host will not show it now; SetContentArea and
    // OnOverlayReady try again, with the keyboard (nothing is lent).
    return;
  }
  state.shown = true;
  state.shown_focus = false;
  state.keyboard_lent = true;
}

void OverlayManager::ReturnKeyboard(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.keyboard_lent) {
    return;
  }
  it->second.keyboard_lent = false;
  Finish(shell, {});
}

void OverlayManager::OnOutsidePress(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !(InputPanelOpen(shell) || PopupOpen(shell))) {
    return;
  }
  std::vector<Delivery> deliveries;
  // A press on the web page (outside the overlay's own area): with a menu
  // over the popup both end, the menu first, both with the reason of a
  // press outside (EndModal passes its result on to the menu). A press on
  // the popup's box beside the menu is the page's "outside" dismiss, which ends
  // the menu only.
  EndModal(it->second, Dismissed(DismissReason::kOutsideClick), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::OnSpaceSwitched(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  // The Space chooser's Space left the window (Mac SpaceSessionController.
  // swift:1302-1306).
  if (it == shells_.end() ||
      !(ClosesLikeMenu(shell) || SpaceChooserOpen(shell))) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kSpaceSwitch), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::OnFocusedTabChanged(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  // Tab search too (Mac SearchTabsContainerViewController.swift:241-248).
  if (it == shells_.end() || !(InputPanelOpen(shell) || TabSearchOpen(shell))) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kTabChanged), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::OnShortcut(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !ClosesLikeMenu(shell)) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndModal(it->second, Dismissed(DismissReason::kKey), &deliveries);
  Finish(shell, deliveries);
}

void OverlayManager::OnShellGone(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end()) {
    return;
  }
  std::vector<Delivery> deliveries;
  EndAll(it->second, DismissReason::kWindowClosing, &deliveries);
  shells_.erase(it);
  dirty_.erase(shell);
  Run(deliveries);
}

void OverlayManager::EndModal(Shell& state,
                              const OverlayResult& result,
                              std::vector<Delivery>* out) {
  if (!state.has_modal) {
    return;
  }
  EndOverMenu(state,
              result.kind == OverlayResult::Kind::kDismissed
                  ? result
                  : Dismissed(DismissReason::kReplaced),
              out);
  out->push_back({std::move(state.modal.callback), result});
  state.has_modal = false;
  state.modal = Modal();
}

// static
void OverlayManager::EndOverMenu(Shell& state,
                                 const OverlayResult& result,
                                 std::vector<Delivery>* out) {
  if (state.over_id == 0) {
    return;
  }
  out->push_back({std::move(state.over_callback), result});
  state.over_id = 0;
  state.over_menu = MenuSpec();
  state.over_callback = nullptr;
}

void OverlayManager::PresentOverMenu(phi_framework::ShellId shell,
                                     Shell& state) {
  if (state.presented_over == state.over_id) {
    return;
  }
  if (state.presented_over != 0) {
    port_->Post(shell, MakeOverlayClose(state.presented_over));
  }
  if (state.over_id != 0) {
    port_->Post(shell, MakeOverlayOpenMenu(state.over_id, state.over_menu,
                                           state.modal.id));
  }
  state.presented_over = state.over_id;
}

void OverlayManager::EndNotice(Shell& state,
                               size_t index,
                               OverlayResult result,
                               std::vector<Delivery>* out) {
  out->push_back({std::move(state.notices[index].callback), std::move(result)});
  state.notices.erase(state.notices.begin() +
                      static_cast<std::ptrdiff_t>(index));
}

void OverlayManager::EndAll(Shell& state,
                            DismissReason reason,
                            std::vector<Delivery>* out) {
  EndModal(state, Dismissed(reason), out);
  while (!state.notices.empty()) {
    EndNotice(state, 0, Dismissed(reason), out);
  }
}

void OverlayManager::Run(const std::vector<Delivery>& deliveries) {
  ++depth_;
  for (const Delivery& delivery : deliveries) {
    if (delivery.callback) {
      delivery.callback(delivery.result);
    }
  }
  --depth_;
}

void OverlayManager::Finish(phi_framework::ShellId shell,
                            const std::vector<Delivery>& deliveries) {
  dirty_.insert(shell);
  Run(deliveries);
  if (depth_ > 0) {
    return;  // The outer call brings the overlay in line.
  }
  while (!dirty_.empty()) {
    const phi_framework::ShellId next = *dirty_.begin();
    dirty_.erase(dirty_.begin());
    Present(next);
    NotifyModalChanged(next);
  }
}

void OverlayManager::Present(phi_framework::ShellId shell) {
  auto it = shells_.find(shell);
  if (it == shells_.end() || !it->second.ready) {
    return;
  }
  Shell& state = it->second;
  const bool modal = state.has_modal;
  if (modal && state.space_card_id != 0) {
    // A modal item takes the card away until it closes (SetSpaceCard).
    SpaceCardSpec card = std::move(state.space_card);
    HoldSpaceCard(state, std::move(card));
  } else if (!modal && state.held_space_card) {
    // No modal item any more: the held card is shown again, as a new item
    // (the page closed the one it had).
    state.space_card_id = next_id_++;
    state.space_card = std::move(*state.held_space_card);
    state.held_space_card.reset();
  }
  CloseSpaceCard(shell, state);
  const bool space_card = state.space_card_id != 0;
  const bool toasts = state.toast_count > 0;
  const bool pill = PillUp(state);
  const bool card = CardUp(state);
  // The group overview takes the content area with the keyboard as the fog,
  // unless it lent the keyboard to the shell page (LendKeyboard): an item
  // that takes the keyboard, or the cover's end, ends the loan.
  const bool cover = Covered(state);
  if (modal || !cover) {
    state.keyboard_lent = false;
  }
  const OverlayRect strip = NoticeRect(state);
  if (!modal && state.notices.empty() && !toasts && !cover && !pill && !card &&
      !space_card) {
    PresentOverMenu(shell, state);
    if (state.presented_modal != 0) {
      port_->Post(shell, MakeOverlayClose(state.presented_modal));
      state.presented_modal = 0;
    }
    for (const auto& [id, rect] : state.presented_notices) {
      port_->Post(shell, MakeOverlayClose(id));
    }
    state.presented_notices.clear();
    ClosePresentedToasts(shell, state);
    PresentOverview(shell, state);
    PresentFog(shell, state);
    PresentPill(shell, state);
    PresentCard(shell, state);
    if (state.shown && state.space_card_fading != 0 && !state.shown_focus) {
      // The page's last picture may still hold the card: shown without it
      // first, taking nothing, until the page says so (SetSpaceCard).
      ShowAs(shell, state, state.shown_rect, false, state.margin,
             std::vector<OverlayRect>{});
      return;
    }
    if (state.shown) {
      state.shown = false;
      port_->Hide(shell);
    }
    return;
  }
  // The fog's rectangle holds the pill; without the fog the pill's box
  // holds what else is up.
  const bool covered = cover || pill || (card && !modal);
  OverlayMargin fog_margin;
  OverlayRect rect = cover   ? FogRect(state, &fog_margin)
                     : pill  ? PillCoverRect(state, &fog_margin)
                     : modal ? ModalRect(state)
                     : card  ? CardCoverRect(state, &fog_margin)
                             : IdleRect(state, !state.notices.empty(), toasts);
  if (card && !modal && (cover || pill)) {
    // Above the fog and the pill: its box is in the rectangle too.
    rect = Bounding(rect, CardRect(state));
  }
  // Hide gives the keyboard back to where it was (rule 31); a quiet Show
  // does not. The fog and the group overview keep the keyboard, but for a
  // fog over a tab that is not the focused one.
  const bool cover_keyboard = CoverTakesKeyboard(state);
  if (state.shown && state.shown_focus && !modal && !cover_keyboard) {
    state.shown = false;
    port_->Hide(shell);
  }
  // The extensions popup alone: the window stays the client area with no
  // margin while it shows, with or without the menu over it, and only the
  // regions change: a window that moves or changes
  // its size shows the page's last picture at its new place for a frame, and
  // the page learns its size before its origin.
  const bool extensions =
      modal && !covered && state.modal.kind == Modal::Kind::kExtensions;
  if (extensions) {
    rect = FullArea();
  }
  // The Space card lies anywhere in the client area and takes no pointer:
  // the window is the client area, and only the other items take input.
  const bool card_window = space_card && !modal && !cover;
  if (card_window) {
    rect = FullArea();
  }
  const bool input = modal && state.modal.kind == Modal::Kind::kInput;
  // The popups have the menu's shadow.
  const bool popup = modal && state.over_id == 0 &&
                     (state.modal.kind == Modal::Kind::kDownloads ||
                      state.modal.kind == Modal::Kind::kIconPicker ||
                      state.modal.kind == Modal::Kind::kThemePicker);
  const OverlayMargin margin = card_window ? OverlayMargin{}
                               : covered   ? fog_margin
                               : input ? ModalMargin(state, rect, kInputMargin)
                               : popup ? ModalMargin(state, rect, kPopupMargin)
                               : !modal && toasts ? kToastMargin
                                                  : OverlayMargin{};
  // With no cover and no modal item the window holds what is up and the page
  // takes the pointer only in each item's own box: the web page between them
  // is pressed and hovered (Mac AgentSpaceOverlayView.swift:867-877;
  // OverlayToastViewController.swift:219-240).
  std::vector<OverlayRect> regions;
  if (!modal && !cover) {
    regions = ItemRegions(state);
  } else if (!modal && FogUp(state) && !OverviewUp(state) &&
             !(FogArea(state) == state.content_area)) {
    // A fog over one pane: beside it the other
    // pane takes the pointer, and what else is up takes it in its own box.
    regions = ItemRegions(state);
    regions.insert(regions.begin(), rect);
  } else if (modal && !covered && state.modal.kind == Modal::Kind::kTabSearch &&
             state.modal.tab_search_box.width > 0 &&
             state.modal.tab_search_box.height > 0) {
    // Tab search's panel and what else is up: beside them a press reaches
    // what is below (rules 43, 52).
    regions = ItemRegions(state);
    regions.insert(regions.begin(), state.modal.tab_search_box);
  } else if (extensions && state.over_id == 0) {
    // Its box only, as with the window around it before: the shadow and the
    // toasts seen beside it are drawn and a press there is a press outside
    // the overlay (rules 43, 52). With a menu over it the window is one
    // region, as ShowAs defaults.
    regions = {ExtensionsRect(state.modal.extensions)};
  }
  // The idle strip alone (toasts, notices): when something of it leaves and
  // something stays, the window keeps its rectangle and margin and only the
  // regions change, as for the extensions popup: a window that shrinks or
  // moves shows the page's last picture at its new place for a frame, and
  // what stays is gone for it. The window is as large
  // as before only while the strip fits in it; it is small again when it is
  // next shown from hidden. Nothing is timed.
  const bool idle = !modal && !covered;
  OverlayMargin window_margin = margin;
  if (idle && state.shown && !state.shown_focus &&
      state.shown_rect == state.idle_rect &&
      state.margin == state.idle_margin &&
      Contains(state.shown_rect, state.margin, rect, margin)) {
    rect = state.shown_rect;
    window_margin = state.margin;
  }
  std::optional<std::vector<OverlayRect>> wanted;
  if (!regions.empty() || card_window) {
    wanted = std::move(regions);
  }
  if (!ShowAs(shell, state, rect,
              modal || (cover_keyboard && !state.keyboard_lent), window_margin,
              std::move(wanted))) {
    // The host will not show it yet (the Phi window has no client area
    // before it is laid out): it waits, and SetContentArea tries again. A
    // shell that is gone ends it through OnShellGone.
    state.shown = false;
    return;
  }
  if (idle) {
    state.idle_rect = state.shown_rect;
    state.idle_margin = state.margin;
  }
  // The page's own top left: the client area's for a menu, a dialog and a
  // cover, the box's for the input panel and the downloads popup and the
  // strip's for notices.
  const bool whole = state.shown_rect == FullArea();
  // The overlay window is the box grown by the FULL margin, never cut: the
  // framework grows it with bounds.Inset(-margin) (overlay_host.cc:76-80) and
  // what lies outside the client area is simply not drawn. So, as rule 45
  // says, the box's top left is at (left, top) in the page's own coordinates
  // whatever the box's place, and the page starts at (x - left, y - top),
  // which is negative near the window's left or top edge. Under a cover the
  // window is the client area (ShowAs), so the origin is (0, 0).
  const int origin_x = whole ? 0 : state.shown_rect.x - state.margin.left;
  const int origin_y = whole ? 0 : state.shown_rect.y - state.margin.top;
  if (!state.has_layout || state.layout_x != origin_x ||
      state.layout_y != origin_y) {
    port_->Post(shell, MakeOverlayLayout(origin_x, origin_y));
    state.has_layout = true;
    state.layout_x = origin_x;
    state.layout_y = origin_y;
  }
  PresentOverview(shell, state);
  PresentFog(shell, state);
  PresentPill(shell, state);
  PresentCard(shell, state);
  OpenSpaceCard(shell, state);
  if (modal) {
    if (state.presented_modal != state.modal.id) {
      port_->Post(
          shell,
          state.modal.kind == Modal::Kind::kMenu
              ? MakeOverlayOpenMenu(state.modal.id, state.modal.menu)
          : state.modal.kind == Modal::Kind::kInput
              ? MakeOverlayOpenInput(state.modal.id, state.modal.input)
          : state.modal.kind == Modal::Kind::kDownloads
              ? MakeOverlayOpenDownloads(state.modal.id, state.modal.downloads)
          : state.modal.kind == Modal::Kind::kExtensions
              ? MakeOverlayOpenExtensions(state.modal.id,
                                          state.modal.extensions)
          : state.modal.kind == Modal::Kind::kIconPicker
              ? MakeOverlayOpenIconPicker(state.modal.id,
                                          state.modal.icon_picker)
          : state.modal.kind == Modal::Kind::kThemePicker
              ? MakeOverlayOpenThemePicker(state.modal.id,
                                           state.modal.theme_picker)
          : state.modal.kind == Modal::Kind::kSpaceChooser
              ? MakeOverlayOpenSpaceChooser(state.modal.id,
                                            state.modal.space_chooser)
          : state.modal.kind == Modal::Kind::kTabSearch
              ? MakeOverlayOpenTabSearch(state.modal.id, state.modal.tab_search)
          : state.modal.kind == Modal::Kind::kFeedbackForm
              ? MakeOverlayOpenFeedbackForm(state.modal.id,
                                            state.modal.feedback)
          : state.modal.kind == Modal::Kind::kEditor
              ? MakeOverlayOpenEditor(state.modal.id, state.modal.editor)
              : MakeOverlayOpenDialog(state.modal.id, state.modal.dialog));
      state.presented_modal = state.modal.id;
    }
    // After the popup it lies over.
    PresentOverMenu(shell, state);
  } else if (state.presented_modal != 0) {
    PresentOverMenu(shell, state);
    port_->Post(shell, MakeOverlayClose(state.presented_modal));
    state.presented_modal = 0;
  }
  for (auto presented = state.presented_notices.begin();
       presented != state.presented_notices.end();) {
    const uint32_t id = presented->first;
    if (std::none_of(state.notices.begin(), state.notices.end(),
                     [id](const Notice& n) { return n.id == id; })) {
      port_->Post(shell, MakeOverlayClose(id));
      presented = state.presented_notices.erase(presented);
    } else {
      ++presented;
    }
  }
  for (const Notice& notice : state.notices) {
    auto presented = state.presented_notices.find(notice.id);
    if (presented == state.presented_notices.end() ||
        presented->second != strip) {
      port_->Post(shell, MakeOverlayOpenNotice(notice.id, notice.spec, strip.x,
                                               strip.y));
      state.presented_notices[notice.id] = strip;
    }
  }
  if (!toasts) {
    ClosePresentedToasts(shell, state);
    return;
  }
  const OverlayRect stack = ToastRect(state);
  if (state.presented_toasts != state.toasts_json ||
      state.presented_toasts_rect != stack) {
    port_->Post(shell,
                MakeOverlayOpenToasts(state.toasts_id,
                                      {stack.x, stack.y, state.toasts_json}));
    state.presented_toasts = state.toasts_json;
    state.presented_toasts_rect = stack;
    state.presented_toasts_id = state.toasts_id;
  }
}

void OverlayManager::PresentOverview(phi_framework::ShellId shell,
                                     Shell& state) {
  if (!OverviewUp(state)) {
    if (state.presented_overview != 0) {
      port_->Post(shell, MakeOverlayClose(state.presented_overview));
      state.presented_overview = 0;
    }
    return;
  }
  if (state.presented_overview == state.overview_id &&
      state.presented_overview_spec == state.overview &&
      state.presented_overview_rect == state.content_area) {
    return;
  }
  port_->Post(shell,
              MakeOverlayOpenGroupOverview(state.overview_id, state.overview,
                                           state.content_area));
  state.presented_overview = state.overview_id;
  state.presented_overview_spec = state.overview;
  state.presented_overview_rect = state.content_area;
}

void OverlayManager::PresentFog(phi_framework::ShellId shell, Shell& state) {
  if (!FogUp(state)) {
    if (state.presented_fog != 0) {
      port_->Post(shell, MakeOverlayClose(state.presented_fog));
      state.presented_fog = 0;
    }
    return;
  }
  if (state.presented_fog == state.fog_id &&
      state.presented_fog_spec == state.fog &&
      state.presented_fog_rect == FogArea(state)) {
    return;
  }
  port_->Post(shell,
              MakeOverlayOpenFog(state.fog_id, state.fog, FogArea(state)));
  state.presented_fog = state.fog_id;
  state.presented_fog_spec = state.fog;
  state.presented_fog_rect = FogArea(state);
  if (state.agent_cursor) {
    port_->Post(shell, MakeOverlayAgentCursor(state.agent_cursor->first,
                                              state.agent_cursor->second));
  }
}

void OverlayManager::PresentPill(phi_framework::ShellId shell, Shell& state) {
  if (!PillUp(state)) {
    if (state.presented_pill != 0) {
      port_->Post(shell, MakeOverlayClose(state.presented_pill));
      state.presented_pill = 0;
    }
    return;
  }
  if (state.presented_pill == state.pill_id &&
      state.presented_pill_spec == state.pill &&
      state.presented_pill_rect == PillArea(state)) {
    return;
  }
  port_->Post(shell, MakeOverlayOpenAgentPill(state.pill_id, state.pill,
                                              PillArea(state)));
  state.presented_pill = state.pill_id;
  state.presented_pill_spec = state.pill;
  state.presented_pill_rect = PillArea(state);
}

void OverlayManager::PresentCard(phi_framework::ShellId shell, Shell& state) {
  if (!CardUp(state)) {
    if (state.presented_card != 0) {
      port_->Post(shell, MakeOverlayClose(state.presented_card));
      state.presented_card = 0;
    }
    return;
  }
  if (state.presented_card == state.card_id &&
      state.presented_card_spec == state.card &&
      state.presented_card_rect == state.content_area) {
    return;
  }
  port_->Post(shell, MakeOverlayOpenHandoffCard(state.card_id, state.card,
                                                state.content_area));
  state.presented_card = state.card_id;
  state.presented_card_spec = state.card;
  state.presented_card_rect = state.content_area;
}

void OverlayManager::HoldSpaceCard(Shell& state, SpaceCardSpec card) {
  if (state.held_space_card != card) {
    std::fprintf(stderr, "[PhiClient] space card held: a modal item is open\n");
  }
  state.held_space_card = std::move(card);
  state.space_card_id = 0;
  state.space_card = SpaceCardSpec();
}

void OverlayManager::CloseSpaceCard(phi_framework::ShellId shell,
                                    Shell& state) {
  if (state.presented_space_card == 0 ||
      state.presented_space_card == state.space_card_id) {
    return;
  }
  port_->Post(shell, MakeOverlayClose(state.presented_space_card));
  // Until the page says it drew without it (kSpaceCardGone).
  state.space_card_fading = state.presented_space_card;
  state.presented_space_card = 0;
}

void OverlayManager::OpenSpaceCard(phi_framework::ShellId shell, Shell& state) {
  if (state.space_card_id == 0 ||
      state.presented_space_card == state.space_card_id) {
    return;
  }
  std::fprintf(stderr, "[PhiClient] space card shown\n");
  port_->Post(shell,
              MakeOverlayOpenSpaceCard(state.space_card_id, state.space_card));
  state.presented_space_card = state.space_card_id;
  state.space_card_fading = 0;
}

void OverlayManager::ClosePresentedToasts(phi_framework::ShellId shell,
                                          Shell& state) {
  if (state.presented_toasts.empty()) {
    return;
  }
  port_->Post(shell, MakeOverlayClose(state.presented_toasts_id));
  state.presented_toasts.clear();
}

}  // namespace phi_client
