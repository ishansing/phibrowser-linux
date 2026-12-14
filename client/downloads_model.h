// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DOWNLOADS_MODEL_H_
#define CLIENT_DOWNLOADS_MODEL_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"

namespace phi_client {

// The downloads of a Phi window's current Space's profile as its popup list
// shows them. The data is the shared
// interface's capped list (ListDownloadsJson, newest first, at most 20) with
// the agent list (DownloadsJsonForAgent) joined in for what the capped list
// lacks: the start time, the MIME type, whether it can resume and whether
// the warning is the insecure-connection one. The two lists share no id;
// they are joined by (url, target path), which was found unique
// for running, finished and cancelled downloads.

enum class DownloadState { kInProgress, kComplete, kCancelled, kInterrupted };

// The safety state of a download as the shared interface lists it. The one
// place a value of it is read is ParseDownloadList (client/store/
// downloads_json.cc); a value that is not one of these skips the row there,
// as the overlay page's parser does, so the client never lets an action
// through for a row the page does not draw. Written back by DownloadRowsJson.
enum class DownloadDanger {
  kNormal,
  kScanning,
  kWarning,
  kBlocked,
  kPolicyBlocked,
};

struct DownloadRow {
  uint32_t id = 0;
  std::string name;
  std::string url;
  std::string host;
  std::string path;
  DownloadState state = DownloadState::kInProgress;
  bool paused = false;
  double received = 0;
  double total = 0;
  double speed = 0;
  // Unix seconds; 0 while there is none (the framework writes a negative
  // number for a null time).
  int64_t end_time = 0;
  bool exists = true;
  DownloadDanger danger = DownloadDanger::kNormal;
  // From the agent list; the defaults when the row found no partner.
  bool joined = false;
  int64_t start_ms = 0;
  std::string mime;
  bool can_resume = false;
  bool insecure = false;
};

// One row of the agent list, the part the popup uses.
struct DownloadExtra {
  std::string url;
  std::string target_path;
  std::string mime;
  int64_t start_ms = 0;
  bool can_resume = false;
  bool insecure = false;
};

// The framework's JSON (client/store/downloads_json.cc). A row that is not
// readable is skipped; JSON that is not an array gives nothing.
std::vector<DownloadRow> ParseDownloadList(std::string_view json);
std::vector<DownloadExtra> ParseDownloadExtras(std::string_view json);

// Joins `extras` into `rows` (by url and target path), drops the rows Mac
// hides (a local file URL without a target path that is in progress or
// cancelled, DownloadsManager.swift:406-414) and puts the downloads in
// progress first, the rest in the list's order (newest first: Mac sorts the
// rest by start time, DownloadsManager.swift:399-404, and the list already
// is).
std::vector<DownloadRow> ArrangeDownloads(
    std::vector<DownloadRow> rows,
    const std::vector<DownloadExtra>& extras);

// A button of a row, in the order shown (DownloadItemRow.swift:265-375).
struct DownloadButton {
  // copy | pause | resume | cancel | show | remove | retry | keep | discard
  std::string id;
  bool enabled = true;
};
std::vector<DownloadButton> RowButtons(const DownloadRow& row);
// What a toast offers by its own buttons (Toasts.tsx buttonsOf, Mac
// LivingDownloadsListView.swift:456-545), a shorter table than the popup's:
// a running download only its ring (cancel); a finished one show, and "open"
// by double click (CanOpen); a failed one retry where it can resume; a
// cancelled one nothing; a safety state its own (scanning: cancel; warning:
// keep and discard; blocked: discard). Copy and dismiss are the page's.
bool ToastActionAllowed(const DownloadRow& row, const std::string& action);
// A double click opens the file: complete, no safety warning, still there
// (DownloadItemRow.swift:81-90).
bool CanOpen(const DownloadRow& row);
// Whether the page may ask `action` of the row now: an enabled button other
// than copy (the page copies), or "open" when CanOpen.
bool ActionAllowed(const DownloadRow& row, const std::string& action);
// The DownloadAction verb of a page action: retry is resume
// (DownloadItemRow.swift:360-365), discard is remove
// (DownloadsManager.swift:579-581); the others are their own.
std::string FrameworkVerb(const std::string& action);
// Bytes received as a percentage, -1 when the size is unknown.
int Percent(const DownloadRow& row);

// The rows as the overlay page reads them (protocol/README.md, "Overlay",
// kind "downloads").
std::string DownloadRowsJson(const std::vector<DownloadRow>& rows);

// Where the client reads the downloads and asks for an action: the part of
// the shared interface it uses, so a unit test can stand in for it.
class DownloadsSource {
 public:
  virtual ~DownloadsSource() = default;
  virtual std::string ListJson(int64_t window_id) = 0;
  virtual std::string ExtraJson(int64_t window_id) = 0;
  virtual void Act(int64_t window_id, uint32_t id, const char* verb) = 0;
};

// The rows of the Browser `window_id`'s profile, read now.
std::vector<DownloadRow> ReadDownloads(DownloadsSource& source,
                                       int64_t window_id);

// DownloadsSource over the framework given to OnFrameworkReady. Reads
// nothing while there is none.
class FrameworkDownloadsSource final : public DownloadsSource {
 public:
  void set_framework(phi_framework::PhiFramework* framework) {
    framework_ = framework;
  }
  std::string ListJson(int64_t window_id) override;
  std::string ExtraJson(int64_t window_id) override;
  void Act(int64_t window_id, uint32_t id, const char* verb) override;

 private:
  phi_framework::PhiFramework* framework_ = nullptr;
};

}  // namespace phi_client

#endif  // CLIENT_DOWNLOADS_MODEL_H_
