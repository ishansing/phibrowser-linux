// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_window_capture.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/agent_capture_files.h"
#include "client/agent_capture_json.h"
#include "client/agent_channel.h"
#include "client/png_encode.h"
#include "client/window_picture.h"

namespace phi_client {

namespace {

// The message ids of the reader's two requests on a page.
constexpr int kMeasureId = 1;
constexpr int kCaptureId = 2;

}  // namespace

std::vector<std::string> DiscoverShellPages(AgentDevTools& devtools) {
  std::string list;
  if (!devtools.DiscoveryJson("/json/list", &list)) {
    return {};
  }
  return ShellPageTargets(list);
}

ShellPageReader::ShellPageReader(
    AgentDevTools& devtools,
    std::vector<std::string> targets,
    ShellPageQuery query,
    std::function<void(const ShellPageReading&)> done)
    : devtools_(devtools),
      targets_(std::move(targets)),
      query_(std::move(query)),
      done_(std::move(done)) {}

ShellPageReader::~ShellPageReader() {
  // Owners wait for finished(); this only guards a careless one.
  for (const Page& page : pages_) {
    if (page.session != 0) {
      devtools_.CloseSession(page.session);
    }
  }
}

void ShellPageReader::Start() {
  if (targets_.empty()) {
    Finish(ShellPageReading());
    return;
  }
  // Every session is opened before any is asked, so no answer can come
  // while the list is still being built.
  pages_.resize(targets_.size());
  for (size_t i = 0; i < targets_.size(); ++i) {
    pages_[i].session = devtools_.OpenSession(targets_[i].c_str(), this);
  }
  const std::string measure = ShellPageMeasureRequest(kMeasureId);
  for (const Page& page : pages_) {
    if (finished_) {
      return;
    }
    if (page.session != 0) {
      devtools_.SendMessage(page.session, measure.data(), measure.size());
    }
  }
  if (!finished_) {
    Measured();
  }
}

void ShellPageReader::Cancel() {
  if (finished_) {
    return;
  }
  done_ = nullptr;
  Finish(ShellPageReading());
}

void ShellPageReader::OnDevToolsMessage(uint64_t session_id,
                                        const char* json,
                                        size_t length) {
  if (finished_) {
    return;
  }
  const std::string_view message(json, length);
  const std::optional<int> id = DevToolsReplyId(message);
  if (!id) {
    return;  // An event.
  }
  if (session_id == capturing_ && *id == kCaptureId) {
    std::optional<std::string> png = ParseScreenshotPng(message);
    if (!png) {
      Finish(ShellPageReading());
      return;
    }
    reading_.png = std::move(*png);
    Finish(reading_);
    return;
  }
  for (Page& page : pages_) {
    if (page.session != session_id || page.answered || *id != kMeasureId) {
      continue;
    }
    page.answered = true;
    if (const std::optional<ShellPageMetrics> metrics =
            ParseShellPageMetrics(message)) {
      page.measured = true;
      page.matches = metrics->content == query_.content;
      page.space_id = metrics->space_id;
      page.css_width = metrics->css_width;
      page.css_height = metrics->css_height;
      page.scale = metrics->scale;
      page.dark = metrics->dark;
    }
    Measured();
    return;
  }
}

void ShellPageReader::OnDevToolsSessionClosed(uint64_t session_id) {
  if (finished_) {
    return;
  }
  if (session_id == capturing_) {
    Finish(ShellPageReading());
    return;
  }
  for (Page& page : pages_) {
    if (page.session == session_id && !page.answered) {
      page.answered = true;
      Measured();
      return;
    }
  }
}

void ShellPageReader::Measured() {
  if (capturing_ != 0) {
    return;
  }
  const Page* found = nullptr;
  bool ambiguous = false;
  bool all_measured = true;
  for (const Page& page : pages_) {
    if (page.session != 0 && !page.answered) {
      return;  // Still waiting.
    }
    all_measured = all_measured && page.measured;
    if (!page.matches) {
      continue;
    }
    if (found && (page.css_width != found->css_width ||
                  page.css_height != found->css_height ||
                  page.scale != found->scale || page.dark != found->dark)) {
      // Pages alike in the content area but not in size: none can be
      // trusted for the window's size either.
      Finish(ShellPageReading());
      return;
    }
    ambiguous = found != nullptr;
    found = found ? found : &page;
  }
  if (!found) {
    Finish(ShellPageReading());
    return;
  }
  reading_.found = true;
  reading_.ambiguous = ambiguous;
  reading_.css_width = found->css_width;
  reading_.css_height = found->css_height;
  reading_.scale = found->scale;
  reading_.dark = found->dark;
  // Pixels only from a page known to be the window's and to draw the
  // agent's Space now: a page that could not be measured might have been
  // the window's, and a page still drawing another Space draws the user's
  // (the page follows the controller a frame later).
  if (!query_.pixels || ambiguous || !all_measured || found->space_id.empty() ||
      found->space_id != query_.space_id) {
    Finish(reading_);
    return;
  }
  // fromSurface left at its default (true): it answered in every state of
  // a shown shell, minimized included.
  capturing_ = found->session;
  const std::string capture = ShellPageCaptureRequest(kCaptureId);
  devtools_.SendMessage(capturing_, capture.data(), capture.size());
}

void ShellPageReader::Finish(const ShellPageReading& reading) {
  if (finished_) {
    return;
  }
  finished_ = true;
  for (Page& page : pages_) {
    if (page.session != 0) {
      devtools_.CloseSession(page.session);
      page.session = 0;
    }
  }
  if (done_) {
    auto done = std::move(done_);
    done_ = nullptr;
    done(reading);
  }
  // The pixels are the caller's now; a finished reader keeps none.
  reading_.png.clear();
  reading_.png.shrink_to_fit();
}

std::optional<std::string> RunWindowCapture(const WindowCaptureJob& job) {
  if (job.directory.empty() || job.css_width <= 0 || job.css_height <= 0 ||
      !(job.scale > 0)) {
    return std::nullopt;
  }
  // The shell's pixels set the canvas and the scale (the
  // picture's width over the page's CSS width); without them the ground at
  // the page's size times its device scale.
  std::optional<PictureImage> shell;
  if (!job.shell_png.empty()) {
    shell = DecodeCapturePng(job.shell_png);
  }
  int width = 0;
  int height = 0;
  double scale = job.scale;
  if (shell) {
    width = shell->width;
    height = shell->height;
    scale = static_cast<double>(width) / job.css_width;
  } else {
    const long long w = std::llround(job.css_width * job.scale);
    const long long h = std::llround(job.css_height * job.scale);
    if (w <= 0 || h <= 0 || w > kMaxPictureSide || h > kMaxPictureSide) {
      return std::nullopt;
    }
    width = static_cast<int>(w);
    height = static_cast<int>(h);
  }
  if (width <= 0 || height <= 0) {
    return std::nullopt;
  }
  std::optional<PictureImage> web;
  if (!job.web_path.empty() && job.page.width > 0 && job.page.height > 0) {
    if (const std::optional<std::string> bytes =
            ReadAgentPagePicture(job.web_path, kMaxAgentPagePictureBytes)) {
      web = DecodeCapturePng(*bytes);
    }
  }
  const PictureImage picture = ComposeWindowPicture(
      shell ? &*shell : nullptr, width, height, job.ground,
      ScaleToPixels(job.page, scale), web ? &*web : nullptr);
  // The composition is opaque: straight and premultiplied are the same.
  std::vector<uint8_t> bgra(picture.rgba.size());
  for (size_t i = 0; i + 3 < picture.rgba.size(); i += 4) {
    bgra[i] = picture.rgba[i + 2];
    bgra[i + 1] = picture.rgba[i + 1];
    bgra[i + 2] = picture.rgba[i];
    bgra[i + 3] = picture.rgba[i + 3];
  }
  const std::string png = EncodePngFromBgra(bgra.data(), width, height);
  if (png.empty()) {
    return std::nullopt;
  }
  return WriteAgentCapture(job.directory, job.owner, png);
}

}  // namespace phi_client
