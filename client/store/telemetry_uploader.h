// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_TELEMETRY_UPLOADER_H_
#define CLIENT_STORE_TELEMETRY_UPLOADER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "base/values.h"
#include "client/access_controller.h"

// The kernel stays out of this header: it is included by top-level client
// files, which do not see the core's include roots (build-client.py,
// store_sources).
namespace phi_client::telemetry {
class Kernel;
}  // namespace phi_client::telemetry

namespace phi_client {

class HttpClient;
struct HttpResponse;

// The PostHog identity, kept in PhiPreferences.json (never synced:
// client/synced_settings.cc passes every key but the layout mode straight
// through). The anonymous id and the id events are sent under; equal while
// nobody is identified.
inline constexpr StringSettingKey kPosthogAnonymousId{"posthogAnonymousId"};
inline constexpr StringSettingKey kPosthogDistinctId{"posthogDistinctId"};

// The configuration file's name, beside the chrome executable (Windows' name,
// phi_telemetry.cc PhiTelemetry::Start), and the queue's file under <user data
// dir>/Phi/ (Windows' name).
inline constexpr char kTelemetryConfigName[] = "phi_telemetry.json";
inline constexpr char kTelemetrySpoolName[] = "phi_telemetry_spool.json";
// At most this much of the configuration file is read; a longer one is not
// usable (the packaging's own limit, tools/make_package.py).
inline constexpr size_t kTelemetryConfigMaxBytes = size_t{64} * 1024;

// What the uploader needs of the process. All on the UI thread.
class TelemetryPorts {
 public:
  virtual ~TelemetryPorts() = default;
  // Runs `task` on the UI thread from a later task, after at least
  // `delay_ms` (the shell host's PostTask: no cancel, may never run when the
  // browser shuts down first).
  virtual void PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // A monotonic clock and the wall clock, in milliseconds.
  virtual int64_t NowMonotonicMs() = 0;
  virtual int64_t NowUnixMs() = 0;
  // A fresh random id (UUID text): the identity's ids and each event's id.
  virtual std::string NewId() = 0;
  // One line for the log. Never given the configuration's values or a path.
  virtual void Log(const std::string& line) = 0;
};

// The process's ports: tasks through `post` (the shell host's PostTask),
// CLOCK_MONOTONIC and CLOCK_REALTIME, ids as the product makes them
// (store::NewUppercaseUuid), lines on the standard error.
class TelemetryProcessPorts final : public TelemetryPorts {
 public:
  explicit TelemetryProcessPorts(
      std::function<void(int, std::function<void()>)> post);
  void PostDelayed(int delay_ms, std::function<void()> task) override;
  int64_t NowMonotonicMs() override;
  int64_t NowUnixMs() override;
  std::string NewId() override;
  void Log(const std::string& line) override;

 private:
  std::function<void(int, std::function<void()>)> post_;
};

// The client's product analytics: the shell around the core's kernel
// (phi_telemetry_kernel.h). Unconfigured (no file, or one that is not usable)
// it is a null object: every call does nothing and nothing is written.
// Configured, every input posts one task with delay 0 that asks the kernel what
// to do; the only other delays are the kernel's own waits (the idle wait and
// the back-off). A posted task cannot be cancelled, so each carries a
// generation number and returns at once when a newer one was posted. UI thread
// only.
class Telemetry {
 public:
  Telemetry(TelemetryPorts& ports,
            HttpClient& http,
            GlobalPreferences& preferences);
  Telemetry(const Telemetry&) = delete;
  Telemetry& operator=(const Telemetry&) = delete;
  ~Telemetry();

  // Reads the configuration at `config_path` ("" = none: nothing is read); when
  // it is usable, asks `consent` for the user's metrics consent (only then: an
  // unconfigured start reads nothing of the framework) and gives it to the
  // kernel before any event (off resets a stored account id), loads the
  // identity (a new one is stored at once when there is none), the queue a
  // previous run left in `spool_path`, and asks for the first pass.
  // `sender_properties` go into every event. Once. A build that does not
  // `report` (kSupportsAuthentication, client/build_capabilities.h, is false
  // in an open-source build) stays off whatever the file says, and reads
  // neither it nor the consent.
  void Start(const std::string& config_path,
             const std::string& spool_path,
             base::DictValue sender_properties,
             const std::function<bool()>& consent,
             bool report);
  bool configured() const { return kernel_ != nullptr; }

  // One event of `module`, stamped with the wall clock now. Never sends
  // from inside the call (it may come inside a framework callback, rule 7).
  void Capture(std::string_view module,
               std::string_view event,
               const base::DictValue& properties);

  // The identity (Mac Account.swift:187-264). Each does nothing unconfigured or
  // after the exit write, stores a changed identity at once and asks for a
  // pass. SetConsent: the user's metrics consent; off resets an identified user
  // (the kernel's kGatesIdentity). Identify: events go under `sub` from now on,
  // with `client_id` (Chromium's metrics client id; "" = none) as the person
  // property chromium_metrics_client_id (Mac :196-198); nothing without the
  // consent. Reset: back to a new anonymous id when identified. The sub and the
  // id are never logged.
  void SetConsent(bool enabled);
  void Identify(const std::string& sub, const std::string& client_id);
  void Reset();

  // At exit: writes the queue to the spool once, with whatever is in flight; no
  // network, no wait. Every later call, a late answer included, does nothing.
  void WriteSpoolAtExit();
  // At exit, before WriteSpoolAtExit: records one event as Capture does but
  // posts nothing (the shell host may be gone), so the spool written next holds
  // it.
  void CaptureAtExit(std::string_view module,
                     std::string_view event,
                     const base::DictValue& properties);

 private:
  // Hands one event to the kernel; false when off or after the exit write.
  bool Record(std::string_view module,
              std::string_view event,
              const base::DictValue& properties);
  // Asks for a pass from a task with delay 0, at most one outstanding.
  void Wake();
  void Post(int64_t delay_ms);
  void RunPass(uint64_t generation);
  void OnResult(int upload_id, const HttpResponse& response);
  // False when off or after the exit write.
  bool Usable() const { return kernel_ && !exited_; }
  // Stores a changed identity now and asks for a pass.
  void IdentityChanged();
  // Writes what the kernel says changed: the spool, the identity.
  void Persist();
  void WriteSpool();
  void StoreIdentity();

  TelemetryPorts& ports_;
  HttpClient& http_;
  GlobalPreferences& preferences_;
  std::unique_ptr<telemetry::Kernel> kernel_;
  std::string endpoint_;
  std::string key_;
  std::string spool_path_;
  bool started_ = false;
  bool exited_ = false;
  // The latest posted task's number; an older task returns at once.
  uint64_t generation_ = 0;
  bool wake_posted_ = false;
  // Dropped with this object, so a task or an answer that comes later does
  // nothing.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_STORE_TELEMETRY_UPLOADER_H_
