// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/window_picture.h"

#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/png_encode.h"

namespace phi_client {

namespace {

constexpr std::string_view kSignature("\x89PNG\r\n\x1a\n", 8);

// zlib's uncompress2 (zlib.h; since 1.2.9, 2016), from the system library:
// the client links no zlib of its own (Chromium's is not exported), and
// libz.so.1 is on every desktop Linux. It also says how much input it used,
// so data after the stream is seen. Null when it cannot be loaded.
using Uncompress = int (*)(uint8_t* dest,
                           unsigned long* dest_len,
                           const uint8_t* source,
                           unsigned long* source_len);
constexpr int kZOk = 0;

Uncompress LoadUncompress() {
  static const Uncompress kUncompress = []() -> Uncompress {
    void* handle = dlopen("libz.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
      return nullptr;
    }
    // Never closed: the function stays in use for the run.
    return reinterpret_cast<Uncompress>(dlsym(handle, "uncompress2"));
  }();
  return kUncompress;
}

uint32_t ReadBe32(std::string_view bytes, size_t at) {
  return (uint32_t{static_cast<uint8_t>(bytes[at])} << 24) |
         (uint32_t{static_cast<uint8_t>(bytes[at + 1])} << 16) |
         (uint32_t{static_cast<uint8_t>(bytes[at + 2])} << 8) |
         uint32_t{static_cast<uint8_t>(bytes[at + 3])};
}

uint8_t Paeth(int a, int b, int c) {
  const int p = a + b - c;
  const int pa = std::abs(p - a);
  const int pb = std::abs(p - b);
  const int pc = std::abs(p - c);
  if (pa <= pb && pa <= pc) {
    return static_cast<uint8_t>(a);
  }
  return static_cast<uint8_t>(pb <= pc ? b : c);
}

// Undoes the rows' filters of `raw` (each row a filter byte and `stride`
// bytes) in place; false for an unknown filter type.
bool Unfilter(std::vector<uint8_t>* raw, size_t stride, int height, int bpp) {
  uint8_t* data = raw->data();
  for (int y = 0; y < height; ++y) {
    uint8_t* row = data + static_cast<size_t>(y) * (stride + 1);
    const uint8_t* prev = y > 0 ? row - stride : nullptr;  // Unfiltered.
    const uint8_t filter = row[0];
    uint8_t* cur = row + 1;
    for (size_t x = 0; x < stride; ++x) {
      const int a = x >= static_cast<size_t>(bpp) ? cur[x - bpp] : 0;
      const int b = prev ? prev[x] : 0;
      const int c = prev && x >= static_cast<size_t>(bpp) ? prev[x - bpp] : 0;
      switch (filter) {
        case 0:
          break;
        case 1:
          cur[x] = static_cast<uint8_t>(cur[x] + a);
          break;
        case 2:
          cur[x] = static_cast<uint8_t>(cur[x] + b);
          break;
        case 3:
          cur[x] = static_cast<uint8_t>(cur[x] + (a + b) / 2);
          break;
        case 4:
          cur[x] = static_cast<uint8_t>(cur[x] + Paeth(a, b, c));
          break;
        default:
          return false;
      }
    }
  }
  return true;
}

}  // namespace

std::optional<PictureImage> DecodeCapturePng(std::string_view png) {
  if (png.size() < kSignature.size() ||
      png.substr(0, kSignature.size()) != kSignature) {
    return std::nullopt;
  }
  int width = 0;
  int height = 0;
  int bpp = 0;
  bool seen_header = false;
  bool seen_end = false;
  std::string idat;
  size_t at = kSignature.size();
  while (!seen_end) {
    // Length, type, body, CRC; each read only after the bounds are checked.
    if (png.size() - at < 12) {
      return std::nullopt;
    }
    const uint32_t length = ReadBe32(png, at);
    if (length > png.size() - at - 12) {
      return std::nullopt;
    }
    const std::string_view typed = png.substr(at + 4, 4 + length);
    const std::string_view type = typed.substr(0, 4);
    const std::string_view body = typed.substr(4);
    if (Crc32(reinterpret_cast<const uint8_t*>(typed.data()), typed.size()) !=
        ReadBe32(png, at + 8 + length)) {
      return std::nullopt;
    }
    at += 12 + length;
    if (!seen_header) {
      // IHDR comes first (PNG specification 5.6).
      if (type != "IHDR" || body.size() != 13) {
        return std::nullopt;
      }
      const uint32_t w = ReadBe32(body, 0);
      const uint32_t h = ReadBe32(body, 4);
      const uint8_t depth = static_cast<uint8_t>(body[8]);
      const uint8_t colour = static_cast<uint8_t>(body[9]);
      // Compression, filter method and interlace all 0; 8-bit RGB (2) or
      // RGBA (6): what Chromium's captures are.
      if (w == 0 || h == 0 || w > static_cast<uint32_t>(kMaxPictureSide) ||
          h > static_cast<uint32_t>(kMaxPictureSide) || depth != 8 ||
          (colour != 2 && colour != 6) || body[10] != 0 || body[11] != 0 ||
          body[12] != 0) {
        return std::nullopt;
      }
      width = static_cast<int>(w);
      height = static_cast<int>(h);
      bpp = colour == 6 ? 4 : 3;
      seen_header = true;
    } else if (type == "IDAT") {
      idat.append(body);
    } else if (type == "IEND") {
      seen_end = true;
    }
    // Other chunks (gAMA, sRGB, tEXt, ...) are skipped.
  }
  if (idat.empty()) {
    return std::nullopt;
  }
  const Uncompress uncompress = LoadUncompress();
  if (!uncompress) {
    return std::nullopt;
  }
  // Exactly the size the header promises: uncompress2 refuses a stream that
  // would write more (Z_BUF_ERROR), so nothing inflates beyond it; and the
  // whole of the image data is the one stream.
  const size_t stride = static_cast<size_t>(width) * bpp;
  std::vector<uint8_t> raw((stride + 1) * height);
  unsigned long inflated = raw.size();
  unsigned long used = idat.size();
  if (uncompress(raw.data(), &inflated,
                 reinterpret_cast<const uint8_t*>(idat.data()),
                 &used) != kZOk ||
      inflated != raw.size() || used != idat.size()) {
    return std::nullopt;
  }
  if (!Unfilter(&raw, stride, height, bpp)) {
    return std::nullopt;
  }
  PictureImage image;
  image.width = width;
  image.height = height;
  image.rgba.resize(static_cast<size_t>(width) * height * 4);
  for (int y = 0; y < height; ++y) {
    const uint8_t* row = raw.data() + static_cast<size_t>(y) * (stride + 1) + 1;
    uint8_t* out = image.rgba.data() + static_cast<size_t>(y) * width * 4;
    for (size_t x = 0; x < static_cast<size_t>(width); ++x) {
      std::memcpy(out + x * 4, row + x * bpp, 3);
      out[x * 4 + 3] = bpp == 4 ? row[x * bpp + 3] : 255;
    }
  }
  return image;
}

PictureRect ScaleToPixels(const PictureRect& dip, double scale) {
  const auto edge = [scale](int value) {
    return static_cast<int>(std::llround(value * scale));
  };
  const int left = edge(dip.x);
  const int top = edge(dip.y);
  return {left, top, edge(dip.x + dip.width) - left,
          edge(dip.y + dip.height) - top};
}

PictureRect UnionOf(const PictureRect& a, const PictureRect& b) {
  const int left = std::min(a.x, b.x);
  const int top = std::min(a.y, b.y);
  const int right = std::max(a.x + a.width, b.x + b.width);
  const int bottom = std::max(a.y + a.height, b.y + b.height);
  return {left, top, right - left, bottom - top};
}

PictureRect PaneInContent(const PictureRect& content,
                          const PictureRect& pane,
                          const PictureRect& panes) {
  if (panes.width <= 0 || panes.height <= 0) {
    return {};
  }
  // Each edge keeps its share of the panes' extent.
  const auto map = [](int value, int from, int from_size, int to, int to_size) {
    return to + static_cast<int>(std::llround(
                    static_cast<double>(value - from) * to_size / from_size));
  };
  const int left = map(pane.x, panes.x, panes.width, content.x, content.width);
  const int top = map(pane.y, panes.y, panes.height, content.y, content.height);
  const int right =
      map(pane.x + pane.width, panes.x, panes.width, content.x, content.width);
  const int bottom = map(pane.y + pane.height, panes.y, panes.height, content.y,
                         content.height);
  return {left, top, right - left, bottom - top};
}

PictureImage ComposeWindowPicture(const PictureImage* shell,
                                  int width,
                                  int height,
                                  PictureColor ground,
                                  const PictureRect& page,
                                  const PictureImage* web) {
  PictureImage out;
  if (width <= 0 || height <= 0) {
    return out;
  }
  out.width = width;
  out.height = height;
  const size_t pixels = static_cast<size_t>(width) * height;
  if (shell && shell->width == width && shell->height == height &&
      shell->rgba.size() == pixels * 4) {
    out.rgba = shell->rgba;
    // The shell page is opaque; any alpha it has is dropped.
    for (size_t i = 3; i < out.rgba.size(); i += 4) {
      out.rgba[i] = 255;
    }
  } else {
    out.rgba.resize(pixels * 4);
    for (size_t i = 0; i < pixels; ++i) {
      out.rgba[i * 4] = ground.r;
      out.rgba[i * 4 + 1] = ground.g;
      out.rgba[i * 4 + 2] = ground.b;
      out.rgba[i * 4 + 3] = 255;
    }
  }
  if (!web || web->width <= 0 || web->height <= 0 || page.width <= 0 ||
      page.height <= 0 ||
      web->rgba.size() != static_cast<size_t>(web->width) * web->height * 4) {
    return out;
  }
  const int left = std::max(page.x, 0);
  const int top = std::max(page.y, 0);
  const int right = std::min(page.x + page.width, width);
  const int bottom = std::min(page.y + page.height, height);
  for (int y = top; y < bottom; ++y) {
    // Nearest source row and column; the area and the picture are the same
    // size in the usual case, then this is a copy.
    const size_t sy =
        static_cast<size_t>(y - page.y) * web->height / page.height;
    for (int x = left; x < right; ++x) {
      const size_t sx =
          static_cast<size_t>(x - page.x) * web->width / page.width;
      const uint8_t* s = &web->rgba[(sy * web->width + sx) * 4];
      uint8_t* d = &out.rgba[(static_cast<size_t>(y) * width + x) * 4];
      // Over white (Mac :199-203).
      const int a = s[3];
      for (int c = 0; c < 3; ++c) {
        d[c] = static_cast<uint8_t>((s[c] * a + 255 * (255 - a)) / 255);
      }
      d[3] = 255;
    }
  }
  return out;
}

}  // namespace phi_client
