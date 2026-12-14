// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/downloads_model.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/json_write.h"

namespace phi_client {

namespace {

bool Hidden(const DownloadRow& row) {
  return row.url.rfind("file:", 0) == 0 && row.path.empty() &&
         (row.state == DownloadState::kInProgress ||
          row.state == DownloadState::kCancelled);
}

}  // namespace

std::vector<DownloadRow> ArrangeDownloads(
    std::vector<DownloadRow> rows,
    const std::vector<DownloadExtra>& extras) {
  std::vector<DownloadRow> shown;
  shown.reserve(rows.size());
  for (DownloadRow& row : rows) {
    if (Hidden(row)) {
      continue;
    }
    for (const DownloadExtra& extra : extras) {
      if (!row.path.empty() && extra.url == row.url &&
          extra.target_path == row.path) {
        row.joined = true;
        row.start_ms = extra.start_ms;
        row.mime = extra.mime;
        row.can_resume = extra.can_resume;
        row.insecure = extra.insecure;
        break;
      }
    }
    shown.push_back(std::move(row));
  }
  std::stable_partition(shown.begin(), shown.end(), [](const DownloadRow& r) {
    return r.state == DownloadState::kInProgress;
  });
  return shown;
}

std::vector<DownloadButton> RowButtons(const DownloadRow& row) {
  if (row.danger == DownloadDanger::kScanning) {
    return {{"cancel"}};
  }
  if (row.danger == DownloadDanger::kWarning) {
    return {{"keep"}, {"discard"}};
  }
  if (row.danger == DownloadDanger::kBlocked ||
      row.danger == DownloadDanger::kPolicyBlocked) {
    return {{"discard"}};
  }
  switch (row.state) {
    case DownloadState::kInProgress:
      return {{"copy"}, {row.paused ? "resume" : "pause"}, {"cancel"}};
    case DownloadState::kComplete:
      return {{"copy"}, {"show", row.exists}, {"remove"}};
    case DownloadState::kCancelled:
    case DownloadState::kInterrupted:
      if (row.can_resume) {
        return {{"copy"}, {"retry"}, {"remove"}};
      }
      return {{"copy"}, {"remove"}};
  }
  return {};
}

bool CanOpen(const DownloadRow& row) {
  return row.state == DownloadState::kComplete &&
         row.danger == DownloadDanger::kNormal && row.exists;
}

bool ActionAllowed(const DownloadRow& row, const std::string& action) {
  if (action == "open") {
    return CanOpen(row);
  }
  if (action == "copy") {
    return false;
  }
  for (const DownloadButton& button : RowButtons(row)) {
    if (button.id == action) {
      return button.enabled;
    }
  }
  return false;
}

bool ToastActionAllowed(const DownloadRow& row, const std::string& action) {
  switch (row.danger) {
    case DownloadDanger::kScanning:
      return action == "cancel";
    case DownloadDanger::kWarning:
      return action == "keep" || action == "discard";
    case DownloadDanger::kBlocked:
    case DownloadDanger::kPolicyBlocked:
      return action == "discard";
    case DownloadDanger::kNormal:
      break;
  }
  if (action == "open") {
    return CanOpen(row);
  }
  switch (row.state) {
    case DownloadState::kInProgress:
      return action == "cancel";
    case DownloadState::kComplete:
      return action == "show" && row.exists;
    case DownloadState::kInterrupted:
      return action == "retry" && row.can_resume;
    case DownloadState::kCancelled:
      return false;
  }
  return false;
}

std::string FrameworkVerb(const std::string& action) {
  if (action == "retry") {
    return "resume";
  }
  if (action == "discard") {
    return "remove";
  }
  return action;
}

int Percent(const DownloadRow& row) {
  if (row.total <= 0) {
    return -1;
  }
  const double percent = row.received * 100 / row.total;
  return static_cast<int>(std::clamp(percent, 0.0, 100.0));
}

namespace {

const char* StateName(DownloadState state) {
  switch (state) {
    case DownloadState::kInProgress:
      return "in_progress";
    case DownloadState::kComplete:
      return "complete";
    case DownloadState::kCancelled:
      return "cancelled";
    case DownloadState::kInterrupted:
      return "interrupted";
  }
  return "interrupted";
}

const char* DangerName(DownloadDanger danger) {
  switch (danger) {
    case DownloadDanger::kNormal:
      return "normal";
    case DownloadDanger::kScanning:
      return "scanning";
    case DownloadDanger::kWarning:
      return "warning";
    case DownloadDanger::kBlocked:
      return "blocked";
    case DownloadDanger::kPolicyBlocked:
      return "policyBlocked";
  }
  return "normal";
}

// A whole number of bytes. A value that is not finite or does not fit an
// int64_t is 0: the cast of it is undefined.
base::Value Whole(double value) {
  constexpr double kTwoTo63 = 9223372036854775808.0;
  return JsonNumber(value > 0 && value < kTwoTo63 ? static_cast<int64_t>(value)
                                                  : int64_t{0});
}

}  // namespace

std::string DownloadRowsJson(const std::vector<DownloadRow>& rows) {
  base::ListValue list;
  for (const DownloadRow& row : rows) {
    base::ListValue buttons;
    for (const DownloadButton& button : RowButtons(row)) {
      buttons.Append(base::DictValue()
                         .Set("id", button.id)
                         .Set("enabled", button.enabled));
    }
    list.Append(base::DictValue()
                    .Set("id", JsonNumber(row.id))
                    .Set("name", row.name)
                    .Set("url", row.url)
                    .Set("host", row.host)
                    .Set("state", StateName(row.state))
                    .Set("paused", row.paused)
                    .Set("received", Whole(row.received))
                    .Set("total", Whole(row.total))
                    .Set("speed", Whole(row.speed))
                    .Set("percent", Percent(row))
                    .Set("end_time", JsonNumber(row.end_time))
                    .Set("exists", row.exists)
                    .Set("danger", DangerName(row.danger))
                    .Set("insecure", row.insecure)
                    .Set("mime", row.mime)
                    .Set("can_open", CanOpen(row))
                    .Set("can_resume", row.can_resume)
                    .Set("buttons", std::move(buttons)));
  }
  return WriteJson(list);
}

std::vector<DownloadRow> ReadDownloads(DownloadsSource& source,
                                       int64_t window_id) {
  return ArrangeDownloads(ParseDownloadList(source.ListJson(window_id)),
                          ParseDownloadExtras(source.ExtraJson(window_id)));
}

std::string FrameworkDownloadsSource::ListJson(int64_t window_id) {
  const char* json =
      framework_ ? framework_->ListDownloadsJson(window_id) : nullptr;
  return json ? json : "[]";
}

std::string FrameworkDownloadsSource::ExtraJson(int64_t window_id) {
  const char* json =
      framework_ ? framework_->DownloadsJsonForAgent(window_id) : nullptr;
  return json ? json : "[]";
}

void FrameworkDownloadsSource::Act(int64_t window_id,
                                   uint32_t id,
                                   const char* verb) {
  if (framework_) {
    framework_->DownloadAction(window_id, id, verb);
  }
}

}  // namespace phi_client
