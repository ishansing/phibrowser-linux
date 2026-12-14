// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/png_encode.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Independent of the encoder: a bitwise CRC-32 (reflected, 0xEDB88320).
uint32_t SlowCrc32(const std::string& data) {
  uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
  }
  return ~crc;
}

uint32_t SlowAdler32(const std::string& data) {
  uint32_t a = 1;
  uint32_t b = 0;
  for (unsigned char byte : data) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  return (b << 16) | a;
}

uint32_t Be32(const std::string& s, size_t pos) {
  return (static_cast<uint32_t>(static_cast<unsigned char>(s[pos])) << 24) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[pos + 1])) << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[pos + 2])) << 8) |
         static_cast<uint32_t>(static_cast<unsigned char>(s[pos + 3]));
}

// What a decoder of the encoder's output finds.
struct Decoded {
  bool ok = false;
  std::string error;
  uint32_t width = 0;
  uint32_t height = 0;
  int blocks = 0;
  std::string rgba;  // Straight RGBA, rows top-down, filter bytes removed.
};

// Reads the PNG chunk by chunk, checks every CRC, the chunk order, IHDR
// fields, the zlib header and Adler-32, and the stored deflate blocks.
Decoded Decode(const std::string& png) {
  Decoded out;
  auto fail = [&](const char* message) {
    out.error = message;
    return out;
  };
  static const char kSignature[] = "\x89PNG\r\n\x1a\n";
  if (png.compare(0, 8, std::string(kSignature, 8)) != 0) {
    return fail("signature");
  }
  size_t pos = 8;
  std::string idat;
  std::vector<std::string> order;
  bool ended = false;
  while (pos + 12 <= png.size()) {
    const uint32_t length = Be32(png, pos);
    if (pos + 12 + length > png.size()) {
      return fail("chunk past the end");
    }
    const std::string type = png.substr(pos + 4, 4);
    const std::string data = png.substr(pos + 8, length);
    if (Be32(png, pos + 8 + length) != SlowCrc32(type + data)) {
      return fail("bad CRC");
    }
    order.push_back(type);
    if (type == "IHDR") {
      if (length != 13) {
        return fail("IHDR length");
      }
      out.width = Be32(data, 0);
      out.height = Be32(data, 4);
      // 8-bit, colour type 6 (RGBA), deflate, adaptive filtering, no interlace.
      if (data.substr(8, 5) != std::string("\x08\x06\x00\x00\x00", 5)) {
        return fail("IHDR format");
      }
    } else if (type == "IDAT") {
      idat += data;
    } else if (type == "IEND") {
      ended = length == 0;
    }
    pos += 12 + length;
  }
  if (pos != png.size() || !ended) {
    return fail("trailing bytes or no IEND");
  }
  if (order.size() < 3 || order.front() != "IHDR" || order.back() != "IEND") {
    return fail("chunk order");
  }
  if (idat.size() < 6 ||
      ((static_cast<unsigned char>(idat[0]) << 8 |
        static_cast<unsigned char>(idat[1])) %
       31) != 0 ||
      (static_cast<unsigned char>(idat[0]) & 0x0F) != 8) {
    return fail("zlib header");
  }
  std::string raw;
  size_t at = 2;
  bool final_block = false;
  while (!final_block) {
    if (at + 5 > idat.size()) {
      return fail("block header past the end");
    }
    const unsigned char header = static_cast<unsigned char>(idat[at]);
    if ((header & 6) != 0) {
      return fail("not a stored block");
    }
    final_block = (header & 1) != 0;
    const size_t len = static_cast<unsigned char>(idat[at + 1]) |
                       (static_cast<unsigned char>(idat[at + 2]) << 8);
    const size_t nlen = static_cast<unsigned char>(idat[at + 3]) |
                        (static_cast<unsigned char>(idat[at + 4]) << 8);
    if ((len ^ 0xFFFF) != nlen || at + 5 + len > idat.size()) {
      return fail("block length");
    }
    raw += idat.substr(at + 5, len);
    at += 5 + len;
    ++out.blocks;
  }
  if (at + 4 != idat.size() || Be32(idat, at) != SlowAdler32(raw)) {
    return fail("Adler-32 or trailing zlib bytes");
  }
  const size_t row = 1 + static_cast<size_t>(out.width) * 4;
  if (raw.size() != row * out.height) {
    return fail("raw size");
  }
  for (uint32_t y = 0; y < out.height; ++y) {
    if (raw[y * row] != 0) {
      return fail("filter byte is not 0");
    }
    out.rgba += raw.substr(y * row + 1, row - 1);
  }
  out.ok = true;
  return out;
}

std::string Encode(const std::vector<uint8_t>& bgra, int w, int h) {
  return EncodePngFromBgra(bgra.data(), w, h);
}

TEST(PngEncodeTest, ChecksumsMatchTheirDefinitions) {
  const std::string text = "123456789";
  const auto* bytes = reinterpret_cast<const uint8_t*>(text.data());
  EXPECT_EQ(0xCBF43926u, Crc32(bytes, text.size()));  // The CRC-32 check value.
  EXPECT_EQ(0x091E01DEu, Adler32(bytes, text.size()));
  EXPECT_EQ(0u, Crc32(nullptr, 0));
  EXPECT_EQ(1u, Adler32(nullptr, 0));
  // Continuing from a previous result is the same as one call.
  EXPECT_EQ(Crc32(bytes, 9), Crc32(bytes + 4, 5, Crc32(bytes, 4)));
  EXPECT_EQ(Adler32(bytes, 9), Adler32(bytes + 4, 5, Adler32(bytes, 4)));
}

TEST(PngEncodeTest, AdlerHandlesLongInputWithoutOverflow) {
  const std::string text(100000, '\xFF');
  EXPECT_EQ(
      SlowAdler32(text),
      Adler32(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

// 2x1: an opaque red pixel and a fully transparent one. The bytes were made
// with Python's zlib (crc32, adler32) and struct, by hand-building the stored
// block, not by this encoder.
TEST(PngEncodeTest, TinyImageIsByteForByteTheKnownPng) {
  const std::vector<uint8_t> bgra = {0, 0, 255, 255, 0, 0, 0, 0};
  const uint8_t kExpected[] = {
      0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00,
      0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
      0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xF4, 0x22, 0x7F, 0x8A,
      0x00, 0x00, 0x00, 0x14, 0x49, 0x44, 0x41, 0x54, 0x78, 0x01, 0x01,
      0x09, 0x00, 0xF6, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00,
      0x00, 0x00, 0x0C, 0xFC, 0x01, 0xFF, 0x40, 0xC8, 0x72, 0xBA, 0x00,
      0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
  EXPECT_EQ(
      std::string(reinterpret_cast<const char*>(kExpected), sizeof(kExpected)),
      Encode(bgra, 2, 1));
}

TEST(PngEncodeTest, OutputDecodesToTheSamePixels) {
  const int w = 16;
  const int h = 16;
  std::vector<uint8_t> bgra;
  std::string expected;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      // Opaque pixels: premultiplied equals straight.
      const uint8_t b = static_cast<uint8_t>(x * 16);
      const uint8_t g = static_cast<uint8_t>(y * 16);
      const uint8_t r = static_cast<uint8_t>((x + y) * 8);
      bgra.insert(bgra.end(), {b, g, r, 255});
      expected += std::string({static_cast<char>(r), static_cast<char>(g),
                               static_cast<char>(b), static_cast<char>(255)});
    }
  }
  const Decoded decoded = Decode(Encode(bgra, w, h));
  ASSERT_TRUE(decoded.ok) << decoded.error;
  EXPECT_EQ(16u, decoded.width);
  EXPECT_EQ(16u, decoded.height);
  EXPECT_EQ(1, decoded.blocks);
  EXPECT_EQ(expected, decoded.rgba);
}

TEST(PngEncodeTest, ColourIsUnpremultiplied) {
  // Premultiplied (b, g, r, a): half-transparent white-ish, quarter alpha,
  // transparent with garbage colour, and a colour above its alpha (invalid
  // premultiplied data must not wrap around).
  const std::vector<uint8_t> bgra = {64,  64,  64, 128, 10, 20,  30,  64,
                                     200, 100, 50, 0,   90, 255, 200, 100};
  const Decoded decoded = Decode(Encode(bgra, 4, 1));
  ASSERT_TRUE(decoded.ok) << decoded.error;
  // RGBA per pixel: 64*255/128 = 127.5 -> 128; r = 30*255/64 = 119.5 -> 120;
  // alpha 0 makes the colour 0; r and g clamp, b = 90*255/100 = 229.5 -> 230.
  const std::vector<uint8_t> expected = {
      128, 128, 128, 128, 120, 80, 40, 64, 0, 0, 0, 0, 255, 255, 230, 100};
  EXPECT_EQ(std::string(expected.begin(), expected.end()), decoded.rgba);
}

TEST(PngEncodeTest, LargeImageIsSplitIntoStoredBlocks) {
  // 200 * (1 + 200*4) = 160200 bytes of image data: three blocks of at most
  // 65535 bytes.
  const int w = 200;
  const int h = 200;
  std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
  for (size_t i = 0; i < bgra.size(); ++i) {
    bgra[i] = static_cast<uint8_t>(i % 4 == 3 ? 255 : (i * 7) & 0xFF);
  }
  const Decoded decoded = Decode(Encode(bgra, w, h));
  ASSERT_TRUE(decoded.ok) << decoded.error;
  EXPECT_EQ(3, decoded.blocks);
  ASSERT_EQ(bgra.size(), decoded.rgba.size());
  for (size_t i = 0; i < bgra.size(); i += 4) {
    ASSERT_EQ(bgra[i + 2], static_cast<uint8_t>(decoded.rgba[i])) << i;
    ASSERT_EQ(bgra[i + 1], static_cast<uint8_t>(decoded.rgba[i + 1])) << i;
    ASSERT_EQ(bgra[i], static_cast<uint8_t>(decoded.rgba[i + 2])) << i;
  }
}

TEST(PngEncodeTest, ImageDataExactlyOneBlockLongHasOneFinalBlock) {
  // 1 + 4*w bytes per row; w = 4095, h = 4: 16381 per row, 65524 in all, just
  // under the block size; w = 4095, h = 5 goes over it.
  std::vector<uint8_t> small(static_cast<size_t>(4095) * 4 * 4, 255);
  EXPECT_EQ(1, Decode(Encode(small, 4095, 4)).blocks);
  std::vector<uint8_t> big(static_cast<size_t>(4095) * 4 * 5, 255);
  EXPECT_EQ(2, Decode(Encode(big, 4095, 5)).blocks);
}

TEST(PngEncodeTest, InvalidInputGivesNothing) {
  const std::vector<uint8_t> pixel = {1, 2, 3, 255};
  EXPECT_EQ("", EncodePngFromBgra(nullptr, 1, 1));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), 0, 1));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), 1, 0));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), -1, 1));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), 1, -5));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), kMaxPngSide + 1, 1));
  EXPECT_EQ("", EncodePngFromBgra(pixel.data(), 1, kMaxPngSide + 1));
  EXPECT_NE("", EncodePngFromBgra(pixel.data(), 1, 1));
}

}  // namespace
}  // namespace phi_client
