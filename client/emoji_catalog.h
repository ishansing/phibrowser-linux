// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_EMOJI_CATALOG_H_
#define CLIENT_EMOJI_CATALOG_H_

#include <string>
#include <string_view>

namespace phi_client {

// The Mac client's emoji catalog (client/emoji_catalog.generated.h, every
// base emoji and skin variant). An id is the code points of the emoji's text,
// upper-case hexadecimal of at least four digits, joined by "-" ("1F680",
// "1F44D-1F3FB"); a Space stores "emoji:" + the id (Mac
// IconPickerSelection.swift:19-33).
inline constexpr std::string_view kEmojiPrefix = "emoji:";

// The emoji's text (UTF-8) for a catalog id, "" when the catalog has none.
// Exact: "1f680" is no id (Mac EmojiCatalog.text(for:), :29-39).
std::string EmojiTextForId(std::string_view id);

// The catalog id of the emoji whose text is `text`, skin variants included,
// U+FE0E and U+FE0F ignored on both sides so that a heart with or without its
// selector is one emoji; "" for none (Mac EmojiCatalog.id(forText:), :41-61).
std::string EmojiIdForText(std::string_view text);

}  // namespace phi_client

#endif  // CLIENT_EMOJI_CATALOG_H_
