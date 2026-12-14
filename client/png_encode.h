// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PNG_ENCODE_H_
#define CLIENT_PNG_ENCODE_H_

#include <cstddef>
#include <cstdint>
#include <string>

namespace phi_client {

// The largest width or height EncodePngFromBgra accepts. Favicons are tens of
// pixels (the framework fetches them at up to 64).
inline constexpr int kMaxPngSide = 4096;

// A PNG (8-bit RGBA, no interlace) of raw premultiplied BGRA pixels, top-down
// and tightly packed (`width * height * 4` bytes), the form
// PhiFramework::TabFaviconBgraById returns (phi_framework_api.h, "raw BGRA
// pixels (premultiplied, top-down)"). The colour is un-premultiplied (a PNG
// holds straight alpha). The image data is a zlib stream of stored
// (uncompressed) blocks: no compression, no library; a favicon is small. The
// empty string when `bgra` is null or a side is not in [1, kMaxPngSide].
std::string EncodePngFromBgra(const uint8_t* bgra, int width, int height);

// The checksums of the format (exposed for the tests): CRC-32 of PNG (ISO
// 3309, as zlib's crc32), continued from `crc` (0 to start), and Adler-32 of
// zlib, continued from `adler` (1 to start).
uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc = 0);
uint32_t Adler32(const uint8_t* data, size_t size, uint32_t adler = 1);

}  // namespace phi_client

#endif  // CLIENT_PNG_ENCODE_H_
