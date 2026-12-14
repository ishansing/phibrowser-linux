// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/png_encode.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace phi_client {

namespace {

// The largest stored deflate block (RFC 1951, 3.2.4: LEN is 16 bits).
constexpr size_t kMaxStoredBlock = 65535;

const std::array<uint32_t, 256>& CrcTable() {
  static const std::array<uint32_t, 256> kTable = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int bit = 0; bit < 8; ++bit) {
        c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      }
      t[n] = c;
    }
    return t;
  }();
  return kTable;
}

void AppendBe32(uint32_t value, std::string* out) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out->push_back(static_cast<char>((value >> shift) & 0xFF));
  }
}

void AppendChunk(const char (&type)[5],
                 const std::string& data,
                 std::string* out) {
  AppendBe32(static_cast<uint32_t>(data.size()), out);
  const std::string body = std::string(type, 4) + data;
  out->append(body);
  AppendBe32(Crc32(reinterpret_cast<const uint8_t*>(body.data()), body.size()),
             out);
}

// premultiplied -> straight, rounded, and never above 255 for colour that is
// above its alpha (not valid premultiplied data, but not trusted either).
uint8_t Unpremultiply(uint8_t colour, uint8_t alpha) {
  if (alpha == 0) {
    return 0;
  }
  if (alpha == 255) {
    return colour;
  }
  return static_cast<uint8_t>(
      std::min<uint32_t>(255, (colour * 255u + alpha / 2u) / alpha));
}

}  // namespace

uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc) {
  const auto& table = CrcTable();
  uint32_t c = ~crc;
  for (size_t i = 0; i < size; ++i) {
    c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  }
  return ~c;
}

uint32_t Adler32(const uint8_t* data, size_t size, uint32_t adler) {
  constexpr uint32_t kBase = 65521;
  uint32_t a = adler & 0xFFFF;
  uint32_t b = adler >> 16;
  for (size_t i = 0; i < size; ++i) {
    a = (a + data[i]) % kBase;
    b = (b + a) % kBase;
  }
  return (b << 16) | a;
}

std::string EncodePngFromBgra(const uint8_t* bgra, int width, int height) {
  if (!bgra || width < 1 || height < 1 || width > kMaxPngSide ||
      height > kMaxPngSide) {
    return "";
  }
  const size_t w = static_cast<size_t>(width);
  const size_t h = static_cast<size_t>(height);
  // Each row: filter type 0 (none), then RGBA.
  std::string raw;
  raw.reserve(h * (1 + w * 4));
  for (size_t y = 0; y < h; ++y) {
    raw.push_back('\0');
    const uint8_t* row = bgra + y * w * 4;
    for (size_t x = 0; x < w; ++x) {
      const uint8_t* p = row + x * 4;  // b, g, r, a
      const uint8_t alpha = p[3];
      raw.push_back(static_cast<char>(Unpremultiply(p[2], alpha)));
      raw.push_back(static_cast<char>(Unpremultiply(p[1], alpha)));
      raw.push_back(static_cast<char>(Unpremultiply(p[0], alpha)));
      raw.push_back(static_cast<char>(alpha));
    }
  }

  // zlib (RFC 1950): CMF 0x78 FLG 0x01 (deflate, 32K window, no dictionary,
  // fastest; 0x7801 is a multiple of 31), the data as stored blocks (RFC 1951
  // 3.2.4: BFINAL bit, BTYPE 00, LEN, NLEN, bytes), then the Adler-32.
  std::string zlib = "\x78\x01";
  for (size_t offset = 0; offset < raw.size();) {
    const size_t length = std::min(kMaxStoredBlock, raw.size() - offset);
    const bool final_block = offset + length == raw.size();
    zlib.push_back(final_block ? '\x01' : '\x00');
    zlib.push_back(static_cast<char>(length & 0xFF));
    zlib.push_back(static_cast<char>(length >> 8));
    zlib.push_back(static_cast<char>(~length & 0xFF));
    zlib.push_back(static_cast<char>((~length >> 8) & 0xFF));
    zlib.append(raw, offset, length);
    offset += length;
  }
  AppendBe32(Adler32(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()),
             &zlib);

  std::string png("\x89PNG\r\n\x1a\n", 8);
  std::string header;
  AppendBe32(static_cast<uint32_t>(width), &header);
  AppendBe32(static_cast<uint32_t>(height), &header);
  header.append("\x08\x06\x00\x00\x00",
                5);  // 8-bit RGBA, deflate, no interlace
  AppendChunk("IHDR", header, &png);
  AppendChunk("IDAT", zlib, &png);
  AppendChunk("IEND", "", &png);
  return png;
}

}  // namespace phi_client
