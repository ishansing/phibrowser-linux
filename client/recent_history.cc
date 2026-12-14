// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/recent_history.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

namespace {

constexpr char kEllipsis[] = "\xE2\x80\xA6";

// One character of `text` at `pos`: its byte length and its width in
// units. A byte that does not start a well-formed sequence is one narrow
// character.
struct Glyph {
  size_t bytes;
  size_t units;
};

bool IsWide(uint32_t cp) {
  return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
         (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
         (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
         (cp >= 0x20000 && cp <= 0x3FFFD);
}

Glyph GlyphAt(std::string_view text, size_t pos) {
  const auto byte = [&](size_t i) {
    return static_cast<uint8_t>(text[pos + i]);
  };
  const uint8_t lead = byte(0);
  size_t length = 1;
  uint32_t cp = lead;
  if (lead >= 0xC2 && lead <= 0xDF) {
    length = 2;
    cp = lead & 0x1F;
  } else if (lead >= 0xE0 && lead <= 0xEF) {
    length = 3;
    cp = lead & 0x0F;
  } else if (lead >= 0xF0 && lead <= 0xF4) {
    length = 4;
    cp = lead & 0x07;
  } else {
    return {1, 1};
  }
  if (pos + length > text.size()) {
    return {1, 1};
  }
  for (size_t i = 1; i < length; ++i) {
    if ((byte(i) & 0xC0) != 0x80) {
      return {1, 1};
    }
    cp = (cp << 6) | (byte(i) & 0x3F);
  }
  return {length, IsWide(cp) ? size_t{2} : size_t{1}};
}

}  // namespace

std::string ElideMiddle(std::string_view utf8) {
  std::vector<Glyph> glyphs;
  size_t total = 0;
  for (size_t pos = 0; pos < utf8.size();) {
    const Glyph glyph = GlyphAt(utf8, pos);
    glyphs.push_back(glyph);
    total += glyph.units;
    pos += glyph.bytes;
  }
  if (total <= kMenuTitleMaxUnits) {
    return std::string(utf8);
  }
  // One unit is the ellipsis; the head gets the odd one.
  const size_t room = kMenuTitleMaxUnits - 1;
  const size_t head_room = (room + 1) / 2;
  const size_t tail_room = room - head_room;
  size_t head_bytes = 0;
  size_t used = 0;
  size_t first_tail = 0;
  for (size_t i = 0; i < glyphs.size(); ++i) {
    if (used + glyphs[i].units > head_room) {
      break;
    }
    used += glyphs[i].units;
    head_bytes += glyphs[i].bytes;
    first_tail = i + 1;
  }
  size_t tail_bytes = 0;
  used = 0;
  for (size_t i = glyphs.size(); i > first_tail; --i) {
    if (used + glyphs[i - 1].units > tail_room) {
      break;
    }
    used += glyphs[i - 1].units;
    tail_bytes += glyphs[i - 1].bytes;
  }
  return std::string(utf8.substr(0, head_bytes)) + kEllipsis +
         std::string(utf8.substr(utf8.size() - tail_bytes));
}

}  // namespace phi_client
