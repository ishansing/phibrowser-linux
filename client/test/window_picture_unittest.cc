// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// The picture of agentSpace.captureWindow. The decoder of the
// page picture an agent names (a hostile file), and the composition of the
// whole window (Mac AgentSpaceRouter+ Capture.swift:127-206; a Linux rule for a
// Space nobody watches).

#include "client/window_picture.h"

#include <dlfcn.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "client/png_encode.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// --- Building test files ----------------------------------------------------

void Be32(std::string* out, uint32_t value) {
  out->push_back(static_cast<char>(value >> 24));
  out->push_back(static_cast<char>(value >> 16));
  out->push_back(static_cast<char>(value >> 8));
  out->push_back(static_cast<char>(value));
}

void Chunk(std::string* png, const char* tag, const std::string& body) {
  Be32(png, static_cast<uint32_t>(body.size()));
  const std::string typed = std::string(tag, 4) + body;
  png->append(typed);
  Be32(png,
       Crc32(reinterpret_cast<const uint8_t*>(typed.data()), typed.size()));
}

// zlib's compress from the system library: the test needs real deflate to
// make a small file that inflates to a lot.
std::string Deflate(const std::string& raw) {
  using Compress =
      int (*)(uint8_t*, unsigned long*, const uint8_t*, unsigned long);
  static Compress compress = [] {
    void* z = dlopen("libz.so.1", RTLD_NOW | RTLD_LOCAL);
    return z ? reinterpret_cast<Compress>(dlsym(z, "compress")) : nullptr;
  }();
  if (!compress) {
    ADD_FAILURE() << "no libz.so.1 for the test";
    return "";
  }
  std::string out(raw.size() + raw.size() / 100 + 64, '\0');
  unsigned long size = out.size();
  if (compress(reinterpret_cast<uint8_t*>(out.data()), &size,
               reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) != 0) {
    ADD_FAILURE() << "compress failed";
    return "";
  }
  out.resize(size);
  return out;
}

struct Header {
  uint32_t width = 2;
  uint32_t height = 2;
  uint8_t depth = 8;
  uint8_t type = 6;  // RGBA.
  uint8_t interlace = 0;
};

std::string Ihdr(const Header& h) {
  std::string body;
  Be32(&body, h.width);
  Be32(&body, h.height);
  body.push_back(static_cast<char>(h.depth));
  body.push_back(static_cast<char>(h.type));
  body.push_back(0);  // Compression.
  body.push_back(0);  // Filter method.
  body.push_back(static_cast<char>(h.interlace));
  return body;
}

// A PNG of `h` whose image data is `raw` (filter bytes included), deflated.
std::string Png(const Header& h, const std::string& raw) {
  std::string png("\x89PNG\r\n\x1a\n", 8);
  Chunk(&png, "IHDR", Ihdr(h));
  Chunk(&png, "IDAT", Deflate(raw));
  Chunk(&png, "IEND", "");
  return png;
}

// The rows of a 2x2 RGBA picture, filter 0: red, green / blue, white.
std::string TwoByTwo() {
  std::string raw;
  raw += '\0';
  raw += std::string("\xff\x00\x00\xff\x00\xff\x00\xff", 8);
  raw += '\0';
  raw += std::string("\x00\x00\xff\xff\xff\xff\xff\xff", 8);
  return raw;
}

std::vector<uint8_t> Pixel(const PictureImage& image, int x, int y) {
  const size_t at = (static_cast<size_t>(y) * image.width + x) * 4;
  return {image.rgba[at], image.rgba[at + 1], image.rgba[at + 2],
          image.rgba[at + 3]};
}

using Rgba = std::vector<uint8_t>;

// --- The decoder ------------------------------------------------------------

// What Chromium's Page.captureScreenshot gives (8-bit RGBA, not interlaced;
// as measured) decodes to its pixels.
TEST(WindowPictureDecodeTest, ReadsAnEightBitRgbaPicture) {
  const std::optional<PictureImage> image =
      DecodeCapturePng(Png(Header(), TwoByTwo()));
  ASSERT_TRUE(image.has_value());
  const PictureImage got = image.value_or(PictureImage());
  EXPECT_EQ(2, got.width);
  EXPECT_EQ(2, got.height);
  EXPECT_EQ((Rgba{255, 0, 0, 255}), Pixel(got, 0, 0));
  EXPECT_EQ((Rgba{0, 255, 0, 255}), Pixel(got, 1, 0));
  EXPECT_EQ((Rgba{0, 0, 255, 255}), Pixel(got, 0, 1));
  EXPECT_EQ((Rgba{255, 255, 255, 255}), Pixel(got, 1, 1));
}

// 8-bit RGB too (opaque), and the rows' filters (Sub, Up, Average, Paeth) as
// the PNG specification defines them.
TEST(WindowPictureDecodeTest, ReadsRgbAndUndoesTheFilters) {
  Header h;
  h.type = 2;
  h.width = 2;
  h.height = 4;
  std::string raw;
  // Row 0, Sub: (10,20,30) then (10,20,30)+(5,5,5).
  raw += '\1';
  raw += std::string("\x0a\x14\x1e\x05\x05\x05", 6);
  // Row 1, Up: row 0 + 1 each.
  raw += '\2';
  raw += std::string("\x01\x01\x01\x01\x01\x01", 6);
  // Row 2, Average: left is 0 for the first pixel, so (up / 2) + 2.
  raw += '\3';
  raw += std::string("\x02\x02\x02\x02\x02\x02", 6);
  // Row 3, Paeth with 0 deltas: copies the predictor.
  raw += '\4';
  raw += std::string(6, '\0');
  const std::optional<PictureImage> image = DecodeCapturePng(Png(h, raw));
  ASSERT_TRUE(image.has_value());
  const PictureImage got = image.value_or(PictureImage());
  EXPECT_EQ((Rgba{10, 20, 30, 255}), Pixel(got, 0, 0));
  EXPECT_EQ((Rgba{15, 25, 35, 255}), Pixel(got, 1, 0));
  EXPECT_EQ((Rgba{11, 21, 31, 255}), Pixel(got, 0, 1));
  EXPECT_EQ((Rgba{16, 26, 36, 255}), Pixel(got, 1, 1));
  // Average: (0 + 11) / 2 + 2 = 7; then ((7 + 16) / 2) + 2 = 13.
  EXPECT_EQ((Rgba{7, 12, 17, 255}), Pixel(got, 0, 2));
  EXPECT_EQ((Rgba{13, 21, 28, 255}), Pixel(got, 1, 2));
  // Paeth of (left 0, up 7, upper-left 0) is up; then of (7, 13, 7) is 13.
  EXPECT_EQ((Rgba{7, 12, 17, 255}), Pixel(got, 0, 3));
  EXPECT_EQ((Rgba{13, 21, 28, 255}), Pixel(got, 1, 3));
}

// Our own encoder's output (stored blocks, several IDAT-free shapes aside)
// reads back: a round trip of the format the verb writes.
TEST(WindowPictureDecodeTest, ReadsWhatTheEncoderWrites) {
  const uint8_t bgra[] = {0, 0, 255, 255, 0, 255, 0, 255};  // red, green.
  const std::optional<PictureImage> image =
      DecodeCapturePng(EncodePngFromBgra(bgra, 2, 1));
  ASSERT_TRUE(image.has_value());
  const PictureImage got = image.value_or(PictureImage());
  EXPECT_EQ((Rgba{255, 0, 0, 255}), Pixel(got, 0, 0));
  EXPECT_EQ((Rgba{0, 255, 0, 255}), Pixel(got, 1, 0));
}

TEST(WindowPictureDecodeTest, RefusesAWrongSignature) {
  std::string png = Png(Header(), TwoByTwo());
  png[1] = 'Q';
  EXPECT_FALSE(DecodeCapturePng(png));
  EXPECT_FALSE(DecodeCapturePng(""));
  EXPECT_FALSE(DecodeCapturePng("GIF89a"));
}

// Cut anywhere, the file is refused (no read past its end: --sanitize).
TEST(WindowPictureDecodeTest, RefusesATruncatedFile) {
  const std::string png = Png(Header(), TwoByTwo());
  for (size_t size = 0; size < png.size(); ++size) {
    EXPECT_FALSE(DecodeCapturePng(png.substr(0, size))) << size;
  }
}

TEST(WindowPictureDecodeTest, RefusesABadChecksum) {
  std::string png = Png(Header(), TwoByTwo());
  png[8 + 8 + 13] ^= 1;  // IHDR's CRC.
  EXPECT_FALSE(DecodeCapturePng(png));
}

// The dimensions are read first and limited before anything is allocated.
TEST(WindowPictureDecodeTest, RefusesHugeDimensionsBeforeInflating) {
  Header h;
  h.width = kMaxPictureSide + 1;
  h.height = 1;
  EXPECT_FALSE(DecodeCapturePng(Png(h, std::string(1, '\0'))));
  h.width = 1;
  h.height = 0x7fffffff;
  EXPECT_FALSE(DecodeCapturePng(Png(h, std::string(1, '\0'))));
  h.width = 0;
  h.height = 1;
  EXPECT_FALSE(DecodeCapturePng(Png(h, std::string(1, '\0'))));
}

// Only the formats Chromium's captures have: no interlace, no 16 bit, no
// palette or grey.
TEST(WindowPictureDecodeTest, RefusesOtherFormats) {
  Header interlaced;
  interlaced.interlace = 1;
  EXPECT_FALSE(DecodeCapturePng(Png(interlaced, TwoByTwo())));
  Header sixteen;
  sixteen.depth = 16;
  std::string wide;
  for (int y = 0; y < 2; ++y) {
    wide += '\0';
    wide += std::string(16, '\x7f');
  }
  EXPECT_FALSE(DecodeCapturePng(Png(sixteen, wide)));
  Header palette;
  palette.type = 3;
  EXPECT_FALSE(DecodeCapturePng(Png(palette, std::string("\0\0\0\0\0\0", 6))));
  Header grey;
  grey.type = 0;
  EXPECT_FALSE(DecodeCapturePng(Png(grey, std::string("\0\0\0\0\0\0", 6))));
}

// A small file that inflates to far more than its header promises (a zlib
// bomb: 32 MB of zeros for a 2x2 picture) is refused: the inflated size is
// capped at what the header allows.
TEST(WindowPictureDecodeTest, RefusesAZlibBomb) {
  const std::string bomb = Png(Header(), std::string(32 << 20, '\0'));
  ASSERT_LT(bomb.size(), 64u * 1024);
  EXPECT_FALSE(DecodeCapturePng(bomb));
}

// Fewer rows than the header says is refused too.
TEST(WindowPictureDecodeTest, RefusesTooLittleImageData) {
  EXPECT_FALSE(DecodeCapturePng(Png(Header(), TwoByTwo().substr(0, 9))));
}

// Data after the image's own zlib stream, inside IDAT, is refused; bytes
// after IEND are not read at all.
TEST(WindowPictureDecodeTest, TrailingData) {
  Header h;
  std::string png("\x89PNG\r\n\x1a\n", 8);
  Chunk(&png, "IHDR", Ihdr(h));
  Chunk(&png, "IDAT", Deflate(TwoByTwo()) + "garbage");
  Chunk(&png, "IEND", "");
  EXPECT_FALSE(DecodeCapturePng(png));
  EXPECT_TRUE(DecodeCapturePng(Png(h, TwoByTwo()) + "after the end"));
}

// An unknown filter type is refused.
TEST(WindowPictureDecodeTest, RefusesAnUnknownFilter) {
  std::string raw = TwoByTwo();
  raw[0] = 5;
  EXPECT_FALSE(DecodeCapturePng(Png(Header(), raw)));
}

// IHDR must come first; a file without IDAT or IEND is no picture.
TEST(WindowPictureDecodeTest, RefusesABrokenChunkOrder) {
  std::string png("\x89PNG\r\n\x1a\n", 8);
  Chunk(&png, "IDAT", Deflate(TwoByTwo()));
  Chunk(&png, "IHDR", Ihdr(Header()));
  Chunk(&png, "IEND", "");
  EXPECT_FALSE(DecodeCapturePng(png));
  // A chunk of IHDR's size but another type, first: not a header.
  std::string text_first("\x89PNG\r\n\x1a\n", 8);
  Chunk(&text_first, "tEXt", Ihdr(Header()));
  Chunk(&text_first, "IHDR", Ihdr(Header()));
  Chunk(&text_first, "IDAT", Deflate(TwoByTwo()));
  Chunk(&text_first, "IEND", "");
  EXPECT_FALSE(DecodeCapturePng(text_first));
  std::string no_end("\x89PNG\r\n\x1a\n", 8);
  Chunk(&no_end, "IHDR", Ihdr(Header()));
  Chunk(&no_end, "IDAT", Deflate(TwoByTwo()));
  EXPECT_FALSE(DecodeCapturePng(no_end));
}

// --- The rectangles ---------------------------------------------------------

// The content area is in DIPs (the page's content_rect); the pictures are in
// device pixels: each edge is scaled and rounded (at 1.5: DIP
// (240,0,685,596) is pixels (360,0,1028,894)).
TEST(WindowPictureRectTest, ScalesTheContentAreaToDevicePixels) {
  const PictureRect content{240, 0, 685, 596};
  EXPECT_EQ((PictureRect{240, 0, 685, 596}), ScaleToPixels(content, 1.0));
  EXPECT_EQ((PictureRect{360, 0, 1028, 894}), ScaleToPixels(content, 1.5));
  EXPECT_EQ((PictureRect{480, 0, 1370, 1192}), ScaleToPixels(content, 2.0));
  // Odd edges at 1.5: 241 * 1.5 = 361.5 -> 362, (241 + 3) * 1.5 = 366.
  EXPECT_EQ((PictureRect{362, 2, 4, 3}),
            ScaleToPixels(PictureRect{241, 1, 3, 2}, 1.5));
}

// In a split the page picture is the active pane's: its rectangle among the
// panes (their union, whatever unit and origin the framework measures in)
// is placed into the content area.
TEST(WindowPictureRectTest, PlacesTheActivePaneInTheContentArea) {
  const PictureRect content{240, 0, 800, 600};
  // Side by side, screen coordinates at some origin.
  const PictureRect left{1000, 200, 396, 600};
  const PictureRect right{1404, 200, 396, 600};
  const PictureRect panes = UnionOf(left, right);
  EXPECT_EQ((PictureRect{1000, 200, 800, 600}), panes);
  EXPECT_EQ((PictureRect{240, 0, 396, 600}),
            PaneInContent(content, left, panes));
  EXPECT_EQ((PictureRect{644, 0, 396, 600}),
            PaneInContent(content, right, panes));
  // Stacked, measured at twice the content's scale.
  const PictureRect top{0, 0, 1600, 596};
  const PictureRect bottom{0, 604, 1600, 596};
  EXPECT_EQ((PictureRect{240, 302, 800, 298}),
            PaneInContent(content, bottom, UnionOf(top, bottom)));
  // A lone tab's pane is the whole area.
  EXPECT_EQ(content, PaneInContent(content, top, top));
  // Nothing to place into: empty.
  EXPECT_EQ(PictureRect(), PaneInContent(content, top, PictureRect()));
}

// --- The composition --------------------------------------------------------

constexpr PictureColor kGround{0xf3, 0xf3, 0xf5};

PictureImage Solid(int width, int height, Rgba colour) {
  PictureImage image;
  image.width = width;
  image.height = height;
  for (int i = 0; i < width * height; ++i) {
    image.rgba.insert(image.rgba.end(), colour.begin(), colour.end());
  }
  return image;
}

// Watched: the shell page's capture, and the page picture over the
// content area, scaled into it (Mac :196-206).
TEST(WindowPictureComposeTest, WatchedIsTheShellWithThePageOverTheArea) {
  const PictureImage shell = Solid(8, 6, {10, 20, 30, 255});
  const PictureImage web = Solid(2, 2, {200, 0, 0, 255});
  const PictureImage out =
      ComposeWindowPicture(&shell, 8, 6, kGround, {4, 2, 4, 4}, &web);
  ASSERT_EQ(8, out.width);
  ASSERT_EQ(6, out.height);
  for (int y = 0; y < 6; ++y) {
    for (int x = 0; x < 8; ++x) {
      const bool in_page = x >= 4 && y >= 2;
      EXPECT_EQ(in_page ? Rgba({200, 0, 0, 255}) : Rgba({10, 20, 30, 255}),
                Pixel(out, x, y))
          << x << "," << y;
    }
  }
}

// Not watched: no shell capture at all; everything outside the page
// is the ground colour, so nothing of the user's side is in the picture.
TEST(WindowPictureComposeTest, NotWatchedIsTheGroundWithThePage) {
  const PictureImage web = Solid(3, 3, {0, 0, 200, 255});
  const PictureImage out =
      ComposeWindowPicture(nullptr, 9, 5, kGround, {3, 1, 3, 3}, &web);
  ASSERT_EQ(9, out.width);
  ASSERT_EQ(5, out.height);
  for (int y = 0; y < 5; ++y) {
    for (int x = 0; x < 9; ++x) {
      const bool in_page = x >= 3 && x < 6 && y >= 1 && y < 4;
      EXPECT_EQ(
          in_page ? Rgba({0, 0, 200, 255}) : Rgba({0xf3, 0xf3, 0xf5, 255}),
          Pixel(out, x, y))
          << x << "," << y;
    }
  }
}

// Where the page paints nothing (transparent) it is white, as a browser
// shows it, not the chrome behind (Mac :199-203, Windows
// phi_window_capture.cc:97-101); half transparent blends over white.
TEST(WindowPictureComposeTest, ThePageIsBackedWithWhite) {
  const PictureImage shell = Solid(2, 1, {0, 0, 0, 255});
  PictureImage web = Solid(2, 1, {0, 0, 0, 0});
  web.rgba[4] = 0;
  web.rgba[5] = 0;
  web.rgba[6] = 0;
  web.rgba[7] = 128;
  const PictureImage out =
      ComposeWindowPicture(&shell, 2, 1, kGround, {0, 0, 2, 1}, &web);
  EXPECT_EQ((Rgba{255, 255, 255, 255}), Pixel(out, 0, 0));
  EXPECT_EQ((Rgba{127, 127, 127, 255}), Pixel(out, 1, 0));
}

// No page picture (none given, or it could not be read): the area is left
// as it is (Mac draws nothing over the panel without webImage, :197).
TEST(WindowPictureComposeTest, WithoutAPagePictureTheAreaIsLeftAlone) {
  const PictureImage out =
      ComposeWindowPicture(nullptr, 4, 2, kGround, {1, 0, 2, 2}, nullptr);
  for (int x = 0; x < 4; ++x) {
    EXPECT_EQ((Rgba{0xf3, 0xf3, 0xf5, 255}), Pixel(out, x, 1)) << x;
  }
}

// The page picture is stretched to the area; an area partly outside the
// canvas is clipped (no write outside: --sanitize).
TEST(WindowPictureComposeTest, StretchesAndClipsThePage) {
  PictureImage web = Solid(2, 1, {255, 0, 0, 255});
  web.rgba[4] = 0;
  web.rgba[5] = 255;
  web.rgba[6] = 0;
  const PictureImage out =
      ComposeWindowPicture(nullptr, 4, 1, kGround, {0, 0, 4, 1}, &web);
  EXPECT_EQ((Rgba{255, 0, 0, 255}), Pixel(out, 1, 0));
  EXPECT_EQ((Rgba{0, 255, 0, 255}), Pixel(out, 2, 0));
  const PictureImage clipped =
      ComposeWindowPicture(nullptr, 4, 2, kGround, {2, 1, 10, 10}, &web);
  EXPECT_EQ((Rgba{255, 0, 0, 255}), Pixel(clipped, 3, 1));
  EXPECT_EQ((Rgba{0xf3, 0xf3, 0xf5, 255}), Pixel(clipped, 1, 1));
  const PictureImage outside =
      ComposeWindowPicture(nullptr, 4, 2, kGround, {-20, -20, 5, 5}, &web);
  EXPECT_EQ((Rgba{0xf3, 0xf3, 0xf5, 255}), Pixel(outside, 0, 0));
}

// A shell capture of another size than the canvas is not used: its pixels
// would not line up with the area.
TEST(WindowPictureComposeTest, AShellOfAnotherSizeIsNotDrawn) {
  const PictureImage shell = Solid(3, 3, {1, 2, 3, 255});
  const PictureImage out =
      ComposeWindowPicture(&shell, 4, 4, kGround, {0, 0, 0, 0}, nullptr);
  EXPECT_EQ((Rgba{0xf3, 0xf3, 0xf5, 255}), Pixel(out, 0, 0));
}

}  // namespace
}  // namespace phi_client
