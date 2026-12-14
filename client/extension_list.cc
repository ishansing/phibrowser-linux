// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/extension_list.h"

#include <algorithm>
#include <string_view>
#include <vector>

namespace phi_client {

namespace {

// Mac ExtensionManager.swift:311-314 (phiExtensionIds).
constexpr std::string_view kPhiExtensionIds[] = {
    "pjlnhbfabokjejbhmgghmjiaknfhnima", "pjgdkljlcbjgedgeppodjijjphfcplno",
    "fenmfiepnpdlhplemgijlimpbebebljo", "ickhcgejficcoofnjnnobadfdnfbilnm"};
// The one a NIGHTLY_BUILD hides too (:323-325).
constexpr std::string_view kHiddenInCanary = "fenmfiepnpdlhplemgijlimpbebebljo";

}  // namespace

bool IsHiddenPhiExtension(std::string_view id, bool canary) {
  if (canary) {
    return id == kHiddenInCanary;
  }
  return std::find(std::begin(kPhiExtensionIds), std::end(kPhiExtensionIds),
                   id) != std::end(kPhiExtensionIds);
}

std::vector<ExtensionItem> ShownExtensions(std::vector<ExtensionItem> rows,
                                           bool canary) {
  std::erase_if(rows, [canary](const ExtensionItem& item) {
    return IsHiddenPhiExtension(item.id, canary);
  });
  std::stable_sort(rows.begin(), rows.end(),
                   [](const ExtensionItem& a, const ExtensionItem& b) {
                     if (a.pinned != b.pinned) {
                       return a.pinned;
                     }
                     if (a.pinned) {
                       return a.pinned_index < b.pinned_index;
                     }
                     return a.name < b.name;
                   });
  return rows;
}

}  // namespace phi_client
