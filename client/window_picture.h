// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_WINDOW_PICTURE_H_
#define CLIENT_WINDOW_PICTURE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/png_encode.h"

namespace phi_client {

// The picture of agentSpace.captureWindow: the PNG an agent
// hands in, the shell page's capture, and the whole window composed from
// them. Pure: no file, no thread, no framework.

// A picture's pixels: RGBA, straight alpha, top-down, tightly packed.
struct PictureImage {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
};

// The largest width or height read or written: the encoder's own limit.
inline constexpr int kMaxPictureSide = kMaxPngSide;

// The pixels of a PNG in the format Chromium's Page.captureScreenshot writes
// (8-bit RGB or RGBA, not interlaced);
// nullopt for anything else: a bad signature, a bad checksum, IHDR not
// first, a side of 0 or above kMaxPictureSide, another depth, colour type
// or interlace, an unknown filter, image data that does not inflate to
// exactly what the header promises (so a small file never inflates to more),
// no IEND. Nothing after IEND is read. The header is read before anything
// is allocated for the pixels.
std::optional<PictureImage> DecodeCapturePng(std::string_view png);

// A rectangle: in DIPs, or device pixels, as each function says.
struct PictureRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  friend bool operator==(const PictureRect&, const PictureRect&) = default;
};

// An opaque colour.
struct PictureColor {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
};

// `dip` in device pixels at `scale`: each edge scaled and rounded.
PictureRect ScaleToPixels(const PictureRect& dip, double scale);

// The smallest rectangle that holds both.
PictureRect UnionOf(const PictureRect& a, const PictureRect& b);

// Where `pane`, one of the panes whose union is `panes` (measured in any one
// unit and origin), lies in `content`: its place among the panes, mapped
// onto the content area. Empty when `panes` is.
PictureRect PaneInContent(const PictureRect& content,
                          const PictureRect& pane,
                          const PictureRect& panes);

// The whole window as the verb hands it out, `width` x `height` device
// pixels, opaque: `shell` (the shell page's capture) when it is given and
// of that size, else the ground colour `ground`; then, when `web` is given,
// `page` filled with white and `web` stretched over it, source-over (Mac
// AgentSpaceRouter+Capture.swift:196-206). `page` is clipped to the canvas.
PictureImage ComposeWindowPicture(const PictureImage* shell,
                                  int width,
                                  int height,
                                  PictureColor ground,
                                  const PictureRect& page,
                                  const PictureImage* web);

}  // namespace phi_client

#endif  // CLIENT_WINDOW_PICTURE_H_
