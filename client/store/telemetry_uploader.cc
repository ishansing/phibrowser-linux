// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/telemetry_uploader.h"

#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/values.h"
#include "client/curl_http_client.h"
#include "client/http_client.h"
#include "client/phi_local_store.h"
#include "client/phi_telemetry_kernel.h"
#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

// A spool longer than this is read only up to it (the kernel's rule, as the
// Windows client's ReadFileUtf8): it is then no JSON and gives no rows.
constexpr size_t kSpoolMaxBytes = size_t{8} * 1024 * 1024;

enum class ReadResult { kRead, kMissing, kFailed, kTooLarge };

// Reads at most `max_bytes` of `path`; kTooLarge when it holds more.
ReadResult ReadUpTo(const std::string& path,
                    size_t max_bytes,
                    std::string* text) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return errno == ENOENT ? ReadResult::kMissing : ReadResult::kFailed;
  }
  text->clear();
  char buffer[16 * 1024];
  ReadResult result = ReadResult::kRead;
  while (true) {
    const ssize_t n = read(fd, buffer, sizeof(buffer));
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      result = ReadResult::kFailed;
      break;
    }
    if (n == 0) {
      break;
    }
    const size_t room = max_bytes - text->size();
    if (static_cast<size_t>(n) > room) {
      text->append(buffer, room);
      result = ReadResult::kTooLarge;
      break;
    }
    text->append(buffer, static_cast<size_t>(n));
  }
  close(fd);
  return result;
}

// The allow-list of the modules this client sends (Linux's table; Windows
// phi_telemetry.cc:345-418 is the privacy review's). `settings`: the keys of
// the launch snapshot.
std::map<std::string, std::set<std::string, std::less<>>, std::less<>>
AllowedProperties() {
  return {
      {"app",
       {"from_background", "version", "build", "previous_version",
        "previous_build", "layout_mode", "ai_enabled", "is_guest_mode"}},
      {"settings",
       {"new_tab_behavior", "layout_mode", "appearance",
        "is_phi_default_browser", "peek_view_enabled", "always_show_full_url",
        "show_open_tab_indicators", "dim_unloaded_tab_icons",
        "restore_last_session_enabled", "developer_mode_enabled",
        "cdp_agent_access_enabled", "auto_tab_groups_enabled",
        "agent_user_spaces_enabled"}},
      {"account", {"trigger"}},
      {"oobe",
       {"step", "step_index", "is_guest", "duration_seconds", "steps_completed",
        "total_duration_seconds", "last_step", "reason"}},
  };
}

// The person property an $identify may set: Chromium's metrics client id
// (Mac Account.swift:196-198).
constexpr char kMetricsClientIdProperty[] = "chromium_metrics_client_id";

// `text` with A-Z in lower case.
std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

int64_t ClockMs(clockid_t clock) {
  struct timespec now = {};
  clock_gettime(clock, &now);
  return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

}  // namespace

TelemetryProcessPorts::TelemetryProcessPorts(
    std::function<void(int, std::function<void()>)> post)
    : post_(std::move(post)) {}

void TelemetryProcessPorts::PostDelayed(int delay_ms,
                                        std::function<void()> task) {
  post_(delay_ms, std::move(task));
}

int64_t TelemetryProcessPorts::NowMonotonicMs() {
  return ClockMs(CLOCK_MONOTONIC);
}

int64_t TelemetryProcessPorts::NowUnixMs() {
  return ClockMs(CLOCK_REALTIME);
}

std::string TelemetryProcessPorts::NewId() {
  return store::NewUppercaseUuid();
}

void TelemetryProcessPorts::Log(const std::string& line) {
  std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
}

Telemetry::Telemetry(TelemetryPorts& ports,
                     HttpClient& http,
                     GlobalPreferences& preferences)
    : ports_(ports), http_(http), preferences_(preferences) {}

Telemetry::~Telemetry() = default;

void Telemetry::Start(const std::string& config_path,
                      const std::string& spool_path,
                      base::DictValue sender_properties,
                      const std::function<bool()>& consent,
                      bool report) {
  if (started_) {
    return;
  }
  started_ = true;
  if (!report) {
    // Mac compiles its reporting out of such a build (AppController.swift:
    // 316-321).
    ports_.Log("telemetry: off (this build does not report)");
    return;
  }
  std::string text;
  const ReadResult read =
      config_path.empty()
          ? ReadResult::kMissing
          : ReadUpTo(config_path, kTelemetryConfigMaxBytes, &text);
  if (read == ReadResult::kMissing) {
    ports_.Log("telemetry: off (no configuration)");
    return;
  }
  // The kernel's rule, then Linux's own: its HTTP client reaches plain http
  // only on loopback (IsUrlAllowed), and a report needs the key and the PostHog
  // shape.
  std::optional<telemetry::Config> config;
  if (read == ReadResult::kRead) {
    config = telemetry::ParseConfig(text);
  }
  if (!config || !IsUrlAllowed(config->endpoint) || config->key.empty() ||
      config->format != "posthog") {
    ports_.Log("telemetry: off (configuration not usable)");
    return;
  }
  endpoint_ = config->endpoint;
  key_ = config->key;
  spool_path_ = spool_path;

  // The identity: a fresh id for both when none is stored; a stored
  // anonymous id alone is also the id events go under.
  telemetry::Identity identity;
  identity.anonymous_id = preferences_.StringSetting(kPosthogAnonymousId);
  identity.distinct_id = preferences_.StringSetting(kPosthogDistinctId);
  if (identity.anonymous_id.empty()) {
    identity.anonymous_id = ports_.NewId();
  }
  if (identity.distinct_id.empty()) {
    identity.distinct_id = identity.anonymous_id;
  }
  telemetry::Options options;
  options.consent_mode = telemetry::ConsentMode::kGatesIdentity;
  options.allowed = AllowedProperties();
  options.identity_set_keys = {kMetricsClientIdProperty};
  // One id per event, kept in the spool and sent with every retry, so that
  // the service drops the copy of an event sent again after an exit. A v4
  // UUID: the client's base library has no UUIDv7, which the service prefers.
  // In lower case, the form RFC 9562 writes and every parser reads (the
  // ports' ids are upper case; the identity keeps those). The ports outlive
  // the kernel (both belong to this object's owner and this object).
  options.new_event_id = [&ports = ports_] {
    return LowerAscii(ports.NewId());
  };
  const int64_t now = ports_.NowMonotonicMs();
  kernel_ = std::make_unique<telemetry::Kernel>(
      std::move(*config), std::move(options), std::move(sender_properties),
      identity, now);
  // One SetConsent right after construction, before any event. Without consent
  // a leftover identified id is reset here, as Mac's anonymous launch does
  // (AppController.swift:368-370); with it the stored identity stays (Mac
  // resets at launch only a guest or an opted-out user).
  kernel_->SetConsent(consent && consent(), now, ports_.NewId());
  StoreIdentity();
  std::string spool;
  const ReadResult spool_read = ReadUpTo(spool_path_, kSpoolMaxBytes, &spool);
  if (spool_read == ReadResult::kRead || spool_read == ReadResult::kTooLarge) {
    kernel_->LoadSpool(spool);
  }
  ports_.Log("telemetry: on");
  Wake();
}

void Telemetry::Capture(std::string_view module,
                        std::string_view event,
                        const base::DictValue& properties) {
  if (Record(module, event, properties)) {
    Wake();
  }
}

void Telemetry::SetConsent(bool enabled) {
  if (!Usable()) {
    return;
  }
  kernel_->SetConsent(enabled, ports_.NowMonotonicMs(), ports_.NewId());
  IdentityChanged();
}

void Telemetry::Identify(const std::string& sub, const std::string& client_id) {
  if (!Usable()) {
    return;
  }
  base::DictValue set;
  if (!client_id.empty()) {
    set.Set(kMetricsClientIdProperty, client_id);
  }
  kernel_->Identify(sub, set, ports_.NewId(), ports_.NowUnixMs());
  IdentityChanged();
}

void Telemetry::Reset() {
  if (!Usable()) {
    return;
  }
  kernel_->Reset(ports_.NewId());
  IdentityChanged();
}

void Telemetry::IdentityChanged() {
  // Stored now, not by the pass: a quit before the pass must not leave the
  // old id for the next start to send under.
  if (kernel_->identity_dirty()) {
    StoreIdentity();
  }
  Wake();
}

void Telemetry::WriteSpoolAtExit() {
  if (exited_) {
    return;
  }
  exited_ = true;
  if (kernel_) {
    WriteSpool();
  }
}

void Telemetry::CaptureAtExit(std::string_view module,
                              std::string_view event,
                              const base::DictValue& properties) {
  Record(module, event, properties);
}

bool Telemetry::Record(std::string_view module,
                       std::string_view event,
                       const base::DictValue& properties) {
  if (!Usable()) {
    return false;
  }
  kernel_->Record(module, event, properties, ports_.NowUnixMs());
  return true;
}

void Telemetry::Wake() {
  if (wake_posted_) {
    return;
  }
  wake_posted_ = true;
  Post(0);
}

void Telemetry::Post(int64_t delay_ms) {
  const uint64_t generation = ++generation_;
  std::weak_ptr<bool> alive = alive_;
  ports_.PostDelayed(static_cast<int>(delay_ms), [this, alive, generation] {
    if (alive.lock()) {
      RunPass(generation);
    }
  });
}

void Telemetry::RunPass(uint64_t generation) {
  if (exited_ || generation != generation_) {
    return;
  }
  wake_posted_ = false;
  const telemetry::Step step = kernel_->Poll(ports_.NowMonotonicMs());
  if (step.upload) {
    HttpRequest request;
    request.method = "POST";
    request.url = endpoint_;
    request.headers = {{"Content-Type", "application/json"},
                       {"Authorization", "Bearer " + key_}};
    request.body = step.upload->body;
    const int id = step.upload->id;
    std::weak_ptr<bool> alive = alive_;
    // `done` may come before Send returns: OnResult then reports to the
    // kernel and writes, and asks for the next pass by a posted task,
    // never by a Poll from inside this one.
    http_.Send(request, [this, alive, id](HttpResponse response) {
      if (alive.lock()) {
        OnResult(id, response);
      }
    });
  }
  Persist();
  if (step.wait_ms >= 0 && !wake_posted_) {
    Post(step.wait_ms);
  }
}

void Telemetry::OnResult(int upload_id, const HttpResponse& response) {
  if (exited_) {
    return;
  }
  kernel_->OnUploadResult(upload_id, response.transport_ok, response.status,
                          ports_.NowMonotonicMs());
  Persist();
  Wake();
}

void Telemetry::Persist() {
  if (kernel_->spool_dirty()) {
    WriteSpool();
  }
  if (kernel_->identity_dirty()) {
    StoreIdentity();
  }
}

void Telemetry::WriteSpool() {
  const std::string text = kernel_->SpoolText();
  if (text.empty()) {
    if (unlink(spool_path_.c_str()) != 0 && errno != ENOENT) {
      ports_.Log("telemetry: spool remove failed");
      return;
    }
  } else {
    const size_t slash = spool_path_.rfind('/');
    if (slash != std::string::npos) {
      MakeDirectories(spool_path_.substr(0, slash));
    }
    if (!port::WriteFileDurable(spool_path_, text)) {
      ports_.Log("telemetry: spool write failed");
      return;
    }
  }
  kernel_->MarkSpoolWritten();
}

void Telemetry::StoreIdentity() {
  const telemetry::Identity& identity = kernel_->identity();
  if (preferences_.StringSetting(kPosthogAnonymousId) !=
      identity.anonymous_id) {
    preferences_.SetStringSetting(kPosthogAnonymousId, identity.anonymous_id);
  }
  if (preferences_.StringSetting(kPosthogDistinctId) != identity.distinct_id) {
    preferences_.SetStringSetting(kPosthogDistinctId, identity.distinct_id);
  }
  kernel_->MarkIdentitySaved();
}

}  // namespace phi_client
