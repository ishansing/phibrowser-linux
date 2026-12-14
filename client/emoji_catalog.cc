// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/emoji_catalog.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/emoji_catalog.generated.h"

namespace phi_client {

namespace {

constexpr uint32_t kTextSelector = 0xFE0E;   // VARIATION SELECTOR-15.
constexpr uint32_t kEmojiSelector = 0xFE0F;  // VARIATION SELECTOR-16.

bool IsSelector(uint32_t point) {
  return point == kTextSelector || point == kEmojiSelector;
}

// The code points of a catalog id ("1F44D-1F3FB"); the table holds only
// well-formed ids (tools/gen_emoji_catalog_test.py).
std::vector<uint32_t> PointsOfId(std::string_view id) {
  std::vector<uint32_t> points;
  uint32_t point = 0;
  for (const char c : id) {
    if (c == '-') {
      points.push_back(point);
      point = 0;
    } else {
      point =
          point * 16 + static_cast<uint32_t>(c <= '9' ? c - '0' : c - 'A' + 10);
    }
  }
  points.push_back(point);
  return points;
}

// The code points of well-formed UTF-8 (no overlong form, no surrogate,
// nothing above U+10FFFF), nullopt for anything else.
std::optional<std::vector<uint32_t>> DecodeUtf8(std::string_view text) {
  std::vector<uint32_t> points;
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<unsigned char>(text[i]);
    size_t length = 0;
    uint32_t point = 0;
    uint32_t minimum = 0;
    if (lead < 0x80) {
      length = 1;
      point = lead;
    } else if ((lead & 0xE0) == 0xC0) {
      length = 2;
      point = lead & 0x1F;
      minimum = 0x80;
    } else if ((lead & 0xF0) == 0xE0) {
      length = 3;
      point = lead & 0x0F;
      minimum = 0x800;
    } else if ((lead & 0xF8) == 0xF0) {
      length = 4;
      point = lead & 0x07;
      minimum = 0x10000;
    } else {
      return std::nullopt;
    }
    if (text.size() - i < length) {
      return std::nullopt;
    }
    for (size_t k = 1; k < length; ++k) {
      const auto next = static_cast<unsigned char>(text[i + k]);
      if ((next & 0xC0) != 0x80) {
        return std::nullopt;
      }
      point = (point << 6) | (next & 0x3F);
    }
    if (point < minimum || point > 0x10FFFF ||
        (point >= 0xD800 && point <= 0xDFFF)) {
      return std::nullopt;
    }
    points.push_back(point);
    i += length;
  }
  return points;
}

void AppendUtf8(uint32_t point, std::string* out) {
  if (point < 0x80) {
    out->push_back(static_cast<char>(point));
  } else if (point < 0x800) {
    out->push_back(static_cast<char>(0xC0 | (point >> 6)));
    out->push_back(static_cast<char>(0x80 | (point & 0x3F)));
  } else if (point < 0x10000) {
    out->push_back(static_cast<char>(0xE0 | (point >> 12)));
    out->push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (point & 0x3F)));
  } else {
    out->push_back(static_cast<char>(0xF0 | (point >> 18)));
    out->push_back(static_cast<char>(0x80 | ((point >> 12) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (point & 0x3F)));
  }
}

std::vector<uint32_t> WithoutSelectors(const std::vector<uint32_t>& points) {
  std::vector<uint32_t> kept;
  for (const uint32_t point : points) {
    if (!IsSelector(point)) {
      kept.push_back(point);
    }
  }
  return kept;
}

}  // namespace

std::string EmojiTextForId(std::string_view id) {
  for (const char* known : kEmojiIds) {
    if (id == known) {
      std::string text;
      for (const uint32_t point : PointsOfId(id)) {
        AppendUtf8(point, &text);
      }
      return text;
    }
  }
  return "";
}

std::string EmojiIdForText(std::string_view text) {
  const std::optional<std::vector<uint32_t>> points = DecodeUtf8(text);
  if (!points) {
    return "";
  }
  const std::vector<uint32_t> key = WithoutSelectors(*points);
  if (key.empty()) {
    return "";
  }
  for (const char* known : kEmojiIds) {
    if (WithoutSelectors(PointsOfId(known)) == key) {
      return known;
    }
  }
  return "";
}

}  // namespace phi_client
