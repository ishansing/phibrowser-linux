// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core with many bookmarks, measured: what one write costs when the
// store is large, what the first read costs, and where the 16 MiB message limit
// is met. Every test here is DISABLED_: they fill stores of up to 50,000 rows
// and are run by hand, never in the default run:
//
//   out/x64/phi_client_tests --gtest_also_run_disabled_tests \
//     --gtest_filter='DataCoreScaleTest.*'
//
// The numbers go to the test's output as "[ MEASURE  ]" lines; nothing is
// asserted about them. The store is filled through the core's own batch
// command (phi_host.proto ImportBookmarks, chunks of at most 1000 rows),
// submitted beside the source on the mount it opened; the measured calls
// are the client's (BookmarkStore, SpaceSource) as the controller makes
// them.
//
// The same fill also measures the store's close and the
// reopen after the process that held it was killed (the tests named
// CloseAndKill; DataCoreScaleTest.DISABLED_HelperForTheKill is their
// helper process and runs only when they start it).

#include <fcntl.h>
#include <linux/prctl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/poll.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ratio>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/space_source_contract.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;

using Clock = std::chrono::steady_clock;

double MillisecondsSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}

// The test process's resident size in KiB (/proc/self/status VmRSS), 0
// when it cannot be read.
long ResidentKib() {
  std::ifstream status("/proc/self/status");
  std::string word;
  while (status >> word) {
    if (word == "VmRSS:") {
      long kib = 0;
      status >> kib;
      return kib;
    }
  }
  return 0;
}

// Sorts |values| (not empty) and returns their median.
double SortedMedian(std::vector<double>& values) {
  std::sort(values.begin(), values.end());
  const size_t n = values.size();
  return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}

void Report(const std::string& what, std::vector<double> times) {
  const size_t n = times.size();
  const double median = SortedMedian(times);
  std::printf("[ MEASURE  ] %s: median %.2f ms, worst %.2f ms (%zu calls)\n",
              what.c_str(), median, times.back(), n);
}

void ReportOnce(const std::string& what, double value, const char* unit) {
  std::printf("[ MEASURE  ] %s: %.2f %s\n", what.c_str(), value, unit);
}

// The core's polls of large messages (none below 1 MiB: nothing is said).
void ReportPolls(const std::string& what, const std::vector<double>& polls) {
  if (!polls.empty()) {
    Report(what + " core poll of the snapshot", polls);
  }
}

// The real core, tapped: the mount's handle and store (for the fill,
// submitted beside the source), the largest message the pump took (the
// BOOKMARKS snapshot of a large store), and, while |watch| is on, the
// Completed events by ticket.
class TappedCoreApi final : public runtime::CoreApi {
 public:
  runtime::CoreStatus Info(std::string* out) override {
    return real_.Info(out);
  }
  runtime::CoreStatus PlannedIds(std::string_view submission,
                                 std::string* out) override {
    return real_.PlannedIds(submission, out);
  }
  runtime::CoreStatus Open(std::string_view request,
                           uint64_t* handle) override {
    {
      // Before the core's Open: the pump may poll MountReady at once.
      std::lock_guard<std::mutex> lock(mutex_);
      timeline_ = Timeline();
      timeline_.open = Clock::now();
    }
    const runtime::CoreStatus status = real_.Open(request, handle);
    std::lock_guard<std::mutex> lock(mutex_);
    handle_ = *handle;
    return status;
  }
  runtime::CoreStatus Submit(uint64_t handle,
                             std::string_view submission,
                             uint64_t* ticket) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (store_.empty()) {
        const std::optional<host_v1::Submission> decoded =
            host_v1::Decode<host_v1::Submission>(submission);
        const auto* execute =
            decoded ? std::get_if<host_v1::Submission::kExecute>(&decoded->work)
                    : nullptr;
        if (execute) {
          store_ = execute->store;
        }
      }
    }
    const Clock::time_point submitted = Clock::now();
    const runtime::CoreStatus status = real_.Submit(handle, submission, ticket);
    TraceSubmit(submission, status == runtime::CoreStatus::kOk ? *ticket : 0,
                submitted);
    return status;
  }
  runtime::CoreStatus CompleteEffect(uint64_t handle,
                                     std::string_view completion) override {
    return real_.CompleteEffect(handle, completion);
  }
  runtime::CoreStatus Poll(uint64_t handle,
                           uint32_t wait_ms,
                           std::string* out) override {
    const Clock::time_point start = Clock::now();
    const runtime::CoreStatus status = real_.Poll(handle, wait_ms, out);
    const Clock::time_point end = Clock::now();
    if (status == runtime::CoreStatus::kOk) {
      Keep(*out,
           std::chrono::duration<double, std::milli>(end - start).count());
      TracePoll(*out, start, end);
    }
    return status;
  }
  runtime::CoreStatus Cancel(uint64_t handle,
                             uint64_t ticket,
                             bool* cancelled) override {
    return real_.Cancel(handle, ticket, cancelled);
  }
  runtime::CoreStatus CancelMount(uint64_t handle) override {
    return real_.CancelMount(handle);
  }
  runtime::CoreStatus BeginClose(uint64_t handle,
                                 uint32_t deadline_ms) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      timeline_.begin_close = Clock::now();
    }
    return real_.BeginClose(handle, deadline_ms);
  }
  runtime::CoreStatus JoinClose(uint64_t handle,
                                uint32_t wait_ms,
                                std::string* out) override {
    const runtime::CoreStatus status = real_.JoinClose(handle, wait_ms, out);
    if (status == runtime::CoreStatus::kOk && !out->empty()) {
      std::lock_guard<std::mutex> lock(mutex_);
      timeline_.joined = Clock::now();
    }
    return status;
  }

  // What the core said about the last mount's open and close:
  // when each step was reached, and its scan progress (Event Verification
  // at the open, Event Closing at the close, DC worker.rs serve and the end
  // of session).
  struct Timeline {
    std::optional<Clock::time_point> open;
    std::optional<Clock::time_point> ready;
    std::optional<Clock::time_point> begin_close;
    std::optional<Clock::time_point> closed;
    std::optional<Clock::time_point> joined;
    host_v1::CloseReport report = host_v1::CloseReport::kUnspecified;
    int verification_events = 0;
    uint64_t verification_rows = 0;
    int closing_events = 0;
    uint64_t closing_rows = 0;
  };
  Timeline TakeTimeline() {
    std::lock_guard<std::mutex> lock(mutex_);
    Timeline timeline = timeline_;
    timeline_ = Timeline();
    return timeline;
  }

  // Submits |command| as the ExecuteCommand of a new operation on the last
  // opened mount's store, beside the source (which does not wait for it),
  // and waits for its Completed. Nullopt when the core did not take it.
  std::optional<host_v1::Completed> Execute(host_v1::Command command) {
    host_v1::Submission submission;
    host_v1::ExecuteCommand& execute =
        submission.work.emplace<host_v1::Submission::kExecute>();
    if (!data_core::RandomOperation(&execute.operation)) {
      return std::nullopt;
    }
    execute.command = std::move(command);
    uint64_t handle = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      execute.store = store_;
      handle = handle_;
      watch_ = true;
    }
    uint64_t ticket = 0;
    if (real_.Submit(handle, host_v1::Encode(submission), &ticket) !=
        runtime::CoreStatus::kOk) {
      return std::nullopt;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    completed_changed_.wait(lock,
                            [&] { return completed_.count(ticket) != 0; });
    std::optional<host_v1::Completed> answer = std::move(completed_[ticket]);
    completed_.clear();
    watch_ = false;
    return answer;
  }

  // The times of the polls since the last call that took a message of at
  // least 1 MiB (a large BOOKMARKS snapshot: the core converts and encodes
  // the event inside the poll, DC crates/phi-ffi/src/runtime.rs
  // phi_core_poll_v1).
  std::vector<double> TakeLargePolls() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<double> polls;
    polls.swap(large_polls_);
    return polls;
  }

  // The mount's traffic, recorded while tracing is on (the
  // source's submits and the pump's polls; Execute above is not traced).
  struct Traffic {
    enum class Kind {
      kExecute,      // the source submitted an ExecuteCommand
      kRead,         // the source submitted a ReadSnapshot
      kOtherSubmit,  // the source submitted anything else
      kCompleted,    // a small Completed event was polled (|ticket| set)
      kSmall,        // another small event
      kLarge,        // an event of kSmallEvent bytes or more (not decoded)
    };
    Kind kind = Kind::kSmall;
    // A submit: the time just before the core's Submit was called (it is
    // recorded after that call returns, so a poll that answers it may come
    // first in the list). A poll: its start (the pump waits inside the
    // poll, so the start says nothing of when the core began the work) and
    // its return.
    Clock::time_point start;
    Clock::time_point end;
    size_t bytes = 0;
    uint64_t ticket = 0;
  };
  void Trace(bool on) {
    std::lock_guard<std::mutex> lock(mutex_);
    tracing_ = on;
    traffic_.clear();
  }
  std::vector<Traffic> TakeTraffic() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Traffic> traffic;
    traffic.swap(traffic_);
    return traffic;
  }

  // The largest polled message since the last call, and its bytes.
  std::string TakeLargest() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string largest;
    largest.swap(largest_);
    return largest;
  }

 private:
  void Keep(const std::string& bytes, double took) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (bytes.size() >= size_t{1} << 20) {
      large_polls_.push_back(took);
    }
    if (bytes.size() > largest_.size()) {
      largest_ = bytes;
    }
    if (bytes.size() < kSmallEvent) {
      Track(bytes);
    }
    if (!watch_) {
      return;
    }
    const std::optional<host_v1::Event> event =
        host_v1::Decode<host_v1::Event>(bytes);
    const host_v1::Completed* completed =
        event ? std::get_if<host_v1::Event::kCompleted>(&event->kind) : nullptr;
    if (completed) {
      completed_[completed->ticket] = *completed;
      completed_changed_.notify_all();
    }
  }

  void TraceSubmit(std::string_view submission,
                   uint64_t ticket,
                   Clock::time_point at) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!tracing_) {
      return;
    }
    Traffic traffic;
    traffic.start = traffic.end = at;
    traffic.bytes = submission.size();
    traffic.ticket = ticket;
    traffic.kind = Traffic::Kind::kOtherSubmit;
    const std::optional<host_v1::Submission> decoded =
        host_v1::Decode<host_v1::Submission>(submission);
    if (decoded && decoded->work.index() == host_v1::Submission::kExecute) {
      traffic.kind = Traffic::Kind::kExecute;
    } else if (decoded && decoded->work.index() == host_v1::Submission::kRead) {
      traffic.kind = Traffic::Kind::kRead;
    }
    traffic_.push_back(traffic);
  }

  void TracePoll(const std::string& bytes,
                 Clock::time_point start,
                 Clock::time_point end) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!tracing_) {
      return;
    }
    Traffic traffic;
    traffic.start = start;
    traffic.end = end;
    traffic.bytes = bytes.size();
    traffic.kind = Traffic::Kind::kLarge;
    if (bytes.size() < kSmallEvent) {
      traffic.kind = Traffic::Kind::kSmall;
      const std::optional<host_v1::Event> event =
          host_v1::Decode<host_v1::Event>(bytes);
      const host_v1::Completed* completed =
          event ? std::get_if<host_v1::Event::kCompleted>(&event->kind)
                : nullptr;
      if (completed) {
        traffic.kind = Traffic::Kind::kCompleted;
        traffic.ticket = completed->ticket;
      }
    }
    traffic_.push_back(traffic);
  }

  // Events of the mount's life are small; snapshots are not decoded here.
  static constexpr size_t kSmallEvent = 4096;

  // Lock held.
  void Track(const std::string& bytes) {
    const std::optional<host_v1::Event> event =
        host_v1::Decode<host_v1::Event>(bytes);
    if (!event) {
      return;
    }
    if (const auto* ready =
            std::get_if<host_v1::Event::kMountReady>(&event->kind)) {
      timeline_.ready = Clock::now();
      if (store_.empty()) {
        store_ = ready->store;
      }
    } else if (const auto* scan =
                   std::get_if<host_v1::Event::kVerification>(&event->kind)) {
      ++timeline_.verification_events;
      timeline_.verification_rows =
          std::max(timeline_.verification_rows, scan->rows);
    } else if (const auto* closing =
                   std::get_if<host_v1::Event::kClosing>(&event->kind)) {
      ++timeline_.closing_events;
      timeline_.closing_rows = std::max(timeline_.closing_rows, closing->rows);
    } else if (const auto* closed =
                   std::get_if<host_v1::Event::kClosed>(&event->kind)) {
      timeline_.closed = Clock::now();
      timeline_.report = closed->report;
    }
  }

  runtime::CoreApi& real_ = runtime::RealCoreApi();
  std::mutex mutex_;
  std::condition_variable completed_changed_;
  uint64_t handle_ = 0;
  std::string store_;
  bool watch_ = false;
  std::map<uint64_t, std::optional<host_v1::Completed>> completed_;
  std::string largest_;
  std::vector<double> large_polls_;
  Timeline timeline_;
  bool tracing_ = false;
  std::vector<Traffic> traffic_;
};

// The shell bound to the source, showing none of the Spaces.
class NoWindows final : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& /*change*/) override {}
  SpaceHold Holds(const std::string& /*space_id*/) const override {
    return SpaceHold::kNone;
  }
};

// The built-in default Space of core_space_source.cc.
SpaceInfo BuiltIn() {
  SpaceInfo info;
  info.id = "default-space";
  info.name = "Default";
  info.color = "#3A6FF8";
  info.icon = "phi:phi-icon-view-grid-add";
  info.profile_id = "Default";
  return info;
}

// The source opened as the client opens an account on the data core
// (data_core_contract_unittest.cc's
// DataCoreImplementation, on the tapped core), guest account.
class ScaleCore {
 public:
  std::unique_ptr<SpaceSource> Open(const std::string& user_data_dir) {
    DataCoreHost host;
    host.list_profiles_json = [] {
      return std::string(
          R"([{"id":"Default","name":"Person 1","loaded":true}])");
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      std::lock_guard<std::mutex> lock(mutex_);
      return shell_.PostTaskFromAnyThread(task, context);
    };
    host.backend = "staging";
    host.open_for_testing = [this](const DataCoreAccount& account,
                                   const DataCoreHost& with) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        directories_.push_back(account.account_dir + "/dataCore");
      }
      return data_core::OpenDataCoreSpaceSourceOn(api_, registry_, account,
                                                  with, BuiltIn());
    };
    ::setenv(kPhiDataCoreSwitch, "1", 1);
    std::unique_ptr<SpaceSource> source =
        OpenCoreSpaceSource(user_data_dir, std::string(), &host);
    ::unsetenv(kPhiDataCoreSwitch);
    source->SetObserver(&no_windows_);
    return source;
  }
  // After a source is gone: waits for its mount to close.
  void Settle() {
    std::vector<std::string> directories;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      directories.swap(directories_);
    }
    for (const std::string& directory : directories) {
      registry_.WaitForClosed(directory);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    shell_.RunAnyThreadTasks();
  }
  TappedCoreApi& api() { return api_; }
  data_core::MountRegistry& registry() { return registry_; }

 private:
  TappedCoreApi api_;
  NoWindows no_windows_;
  std::mutex mutex_;
  FakeShellHost shell_;
  data_core::MountRegistry registry_;
  std::vector<std::string> directories_;
};

constexpr int kFolders = 50;
constexpr int kChunkRows = 1000;  // phi_host.proto ImportBookmarks.
constexpr int kRepeats = 20;

// |value| in decimal, zero-padded to |width| digits.
std::string Padded(int value, size_t width) {
  std::string digits = std::to_string(value);
  return std::string(width > digits.size() ? width - digits.size() : 0, '0') +
         digits;
}

// About 30 characters.
std::string TitleOf(int folder, int row) {
  return "Scale bookmark f" + Padded(folder, 2) + " r" + Padded(row, 6) + " xx";
}

// About 60 characters, a local address (no real site).
std::string UrlOf(int folder, int row) {
  return "http://127.0.0.1:8123/scale/f" + Padded(folder, 2) + "/page-" +
         Padded(row, 6) + "?ref=m";
}

// How a store is filled: |rows| bookmarks in kFolders folders of one Space.
struct Fill {
  host_v1::SpaceOwner owner;
  int rows = 0;
  // Title and URL makers (the limit test passes long ones).
  std::function<std::string(int, int)> title = TitleOf;
  std::function<std::string(int, int)> url = UrlOf;
};

host_v1::SpaceOwner DefaultSpaceOwner() {
  host_v1::SpaceOwner owner;
  owner.profile = "Default";
  owner.space.emplace().kind.emplace<host_v1::SpaceRef::kDefaultSpace>();
  return owner;
}

host_v1::SpaceOwner SpaceOwnerOf(const std::string& space) {
  host_v1::SpaceOwner owner;
  owner.profile = "Default";
  owner.space.emplace().kind.emplace<host_v1::SpaceRef::kSpace>(space);
  return owner;
}

// The ids an ImportBookmarks wrote, or nothing when it was refused.
std::optional<std::vector<std::string>> Imported(
    const std::optional<host_v1::Completed>& completed) {
  const host_v1::BookmarksImported* imported =
      completed ? std::get_if<host_v1::Completed::kBookmarksImported>(
                      &completed->result)
                : nullptr;
  if (!imported || !imported->outcome ||
      imported->outcome->kind.index() == host_v1::Outcome::kRejected) {
    return std::nullopt;
  }
  std::vector<std::string> ids;
  for (const host_v1::ImportedRowResult& row : imported->rows) {
    if (row.skipped) {
      return std::nullopt;
    }
    ids.push_back(row.id);
  }
  return ids;
}

// Fills the store of the mount |api| opened last as |fill| says, with
// ImportBookmarks:
// one chunk of the folders, then each folder's rows in chunks of at most
// kChunkRows. Returns the number of chunks, 0 when one was refused.
int FillStore(TappedCoreApi& api, const Fill& fill) {
  int chunks = 0;
  host_v1::Command folders_command;
  host_v1::ImportBookmarks& folders =
      folders_command.kind.emplace<host_v1::Command::kImportBookmarks>();
  folders.destination.emplace().owner = fill.owner;
  folders.destination->parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  for (int f = 0; f < kFolders; ++f) {
    host_v1::ImportedRow& row = folders.rows.emplace_back();
    row.kind.emplace<host_v1::ImportedRow::kFolder>("Scale folder " +
                                                    std::to_string(f));
    row.source = 1;
  }
  const std::optional<std::vector<std::string>> folder_ids =
      Imported(api.Execute(std::move(folders_command)));
  if (!folder_ids || folder_ids->size() != kFolders) {
    return 0;
  }
  const std::vector<std::string> folder_list =
      folder_ids.value_or(std::vector<std::string>());
  ++chunks;
  const int per_folder = fill.rows / kFolders;
  for (int f = 0; f < kFolders; ++f) {
    for (int first = 0; first < per_folder; first += kChunkRows) {
      host_v1::Command command;
      host_v1::ImportBookmarks& import =
          command.kind.emplace<host_v1::Command::kImportBookmarks>();
      import.destination.emplace().owner = fill.owner;
      import.destination->parent.emplace<host_v1::BookmarkDestination::kFolder>(
          folder_list[f]);
      for (int r = first; r < std::min(per_folder, first + kChunkRows); ++r) {
        host_v1::ImportedRow& row = import.rows.emplace_back();
        host_v1::ImportedBookmark& mark =
            row.kind.emplace<host_v1::ImportedRow::kBookmark>();
        mark.url.emplace().kind.emplace<host_v1::UrlInput::kSerialized>(
            fill.url(f, r));
        mark.title = fill.title(f, r);
        mark.empty_title = host_v1::EmptyTitle::kUseUrl;
        row.source = 1;
      }
      if (!Imported(api.Execute(std::move(command)))) {
        return 0;
      }
      ++chunks;
    }
  }
  return chunks;
}

// What the largest polled message was: its size, and whether it is a
// BOOKMARKS snapshot (and of how many rows). One over the client codec's
// limit (datacore/codec/wire.h kMaxMessageBytes) does not decode at all.
void ReportLargest(const std::string& what, const std::string& bytes) {
  if (bytes.size() > host_v1::kMaxMessageBytes) {
    std::printf(
        "[ MEASURE  ] %s: largest message %zu bytes (%.2f MiB), over the "
        "client codec's limit of %zu bytes: host_v1::Decode refuses it\n",
        what.c_str(), bytes.size(),
        static_cast<double>(bytes.size()) / (1024.0 * 1024.0),
        host_v1::kMaxMessageBytes);
    return;
  }
  const std::optional<host_v1::Event> event =
      host_v1::Decode<host_v1::Event>(bytes);
  const host_v1::Completed* completed =
      event ? std::get_if<host_v1::Event::kCompleted>(&event->kind) : nullptr;
  const host_v1::Snapshot* snapshot =
      completed ? std::get_if<host_v1::Completed::kSnapshot>(&completed->result)
                : nullptr;
  const host_v1::BookmarksSnapshot* rows =
      snapshot ? std::get_if<host_v1::Snapshot::kBookmarks>(&snapshot->content)
               : nullptr;
  std::printf(
      "[ MEASURE  ] %s: largest message %zu bytes (%.2f MiB), %s%zu rows\n",
      what.c_str(), bytes.size(),
      static_cast<double>(bytes.size()) / (1024.0 * 1024.0),
      rows ? "a BOOKMARKS snapshot of " : "not a BOOKMARKS snapshot, ",
      rows ? rows->bookmarks.size() : size_t{0});
  if (!rows) {
    return;
  }
  // The client's decode of it (the pump thread's host_v1::Decode<Event>,
  // datacore/runtime/mount.cc PumpOnce).
  std::vector<double> decodes;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    const std::optional<host_v1::Event> again =
        host_v1::Decode<host_v1::Event>(bytes);
    decodes.push_back(MillisecondsSince(start));
    if (!again) {
      return;
    }
  }
  Report(what + " client decode of the snapshot", decodes);
}

size_t CountMarks(const std::vector<BookmarkNode>& nodes) {
  return static_cast<size_t>(
      std::count_if(nodes.begin(), nodes.end(),
                    [](const BookmarkNode& node) { return !node.folder; }));
}

// kRepeats bookmarks (not folders) of |nodes|, spread over the list.
std::vector<std::string> SomeMarks(const std::vector<BookmarkNode>& nodes) {
  std::vector<std::string> marks;
  for (const BookmarkNode& node : nodes) {
    if (!node.folder) {
      marks.push_back(node.guid);
    }
  }
  std::vector<std::string> some;
  const size_t step = std::max<size_t>(1, marks.size() / kRepeats);
  for (size_t i = 0; i < marks.size() && some.size() < kRepeats; i += step) {
    some.push_back(marks[i]);
  }
  return some;
}

// The helper process of the kill tests (below).
constexpr char kHelperTestName[] = "DISABLED_HelperForTheKill";

// The directory of the test |name| run in the process |pid|.
fs::path FixtureDirectory(pid_t pid, const std::string& name) {
  return fs::temp_directory_path() /
         ("phi_data_core_scale_" + std::to_string(pid) + "_" + name);
}

enum class KillPoint;

class DataCoreScaleTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = FixtureDirectory(
        ::getpid(),
        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    core_.Settle();
    fs::remove_all(root_);
    fs::remove_all(CleanCopy());
  }
  // Where a cleanly closed store is kept between kill runs.
  fs::path CleanCopy() const { return root_.string() + "-clean"; }

  // Opens a source, fills its store as |fill| says (into the default
  // Space; |second_space| set: a second Space is made first and |fill|
  // goes there), closes it. Reports the fill's time. The source reads
  // nothing meanwhile: the core's Changed reaches its model only when the
  // UI thread drains the mount's queue (data_core_mount.h, Threads), and
  // this thread waits for each chunk's answer instead.
  void FillAccount(const std::string& label,
                   Fill fill,
                   bool second_space = false) {
    std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    if (second_space) {
      SpaceInfo space = NewSpace("Second", "");
      space.profile_id = "Default";
      const std::string id = source->CreateSpace(space, "");
      ASSERT_FALSE(id.empty());
      fill.owner = SpaceOwnerOf(id);
    } else {
      fill.owner = DefaultSpaceOwner();
    }
    const Clock::time_point start = Clock::now();
    const int chunks = FillStore(core_.api(), fill);
    const double took = MillisecondsSince(start);
    ASSERT_NE(0, chunks) << "an ImportBookmarks chunk was refused";
    std::printf(
        "[ MEASURE  ] %s fill: %.2f ms for %d rows and %d folders by %d "
        "ImportBookmarks chunks\n",
        label.c_str(), took, fill.rows, kFolders, chunks);
    source.reset();
    core_.Settle();
  }

  // Opens the filled account kRepeats times: from the open to the first
  // complete read (Open returns after its first read of every family,
  // data_core_contract_unittest.cc), and the largest message of the last.
  std::unique_ptr<SpaceSource> MeasureOpen(const std::string& label) {
    std::vector<double> opens;
    std::unique_ptr<SpaceSource> source;
    core_.api().TakeLargePolls();
    for (int i = 0; i < kRepeats; ++i) {
      source.reset();
      core_.Settle();
      core_.api().TakeLargest();
      const Clock::time_point start = Clock::now();
      source = core_.Open(root_.string());
      opens.push_back(MillisecondsSince(start));
    }
    Report(label + " open + first read", opens);
    ReportPolls(label + " open", core_.api().TakeLargePolls());
    ReportLargest(label + " open", core_.api().TakeLargest());
    return source;
  }

  // The measurements on one Space at |rows|.
  void MeasureOneSpace(int rows);
  // The Space list's read with the other rows in a second Space, at |total|
  // rows.
  void MeasureWithASecondSpace(int total);

  struct KillTimes {
    std::vector<std::optional<double>> reopen;
    std::vector<std::optional<double>> ready;
    uint64_t verification_rows = 0;
    // kAfterTheExitWait: how long the helper's close took, and how often
    // it ended within the wait.
    std::vector<std::optional<double>> exit_wait;
    int exit_wait_closed = 0;
  };
  // Three Spaces with a rule each, and five pins in the default Space.
  void AddSpacesPinsAndRules();
  void KillAndReopen(const std::string& label,
                     KillPoint point,
                     int run,
                     size_t rows_before,
                     KillTimes* times);
  // The close, the reopen and the kill at |rows|.
  void MeasureCloseAndKill(int rows);
  // Writes at the top level when it holds |siblings| rows.
  enum class TopFill { kImported, kOneByOne };
  void MeasureSiblings(int siblings, TopFill how);

  ScaleCore core_;
  fs::path root_;
};

void DataCoreScaleTest::MeasureOneSpace(int rows) {
  const std::string label = "data core N=" + std::to_string(rows);
  const long before = ResidentKib();
  Fill fill;
  fill.rows = rows;
  FillAccount(label, fill);
  if (HasFatalFailure()) {
    return;
  }
  std::unique_ptr<SpaceSource> source = MeasureOpen(label);
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  const long after = ResidentKib();
  std::printf(
      "[ MEASURE  ] %s resident: %ld KiB before the fill, %ld KiB after the "
      "first read\n",
      label.c_str(), before, after);
  BookmarkStore* marks = source->Bookmarks();

  // The controller's read of a Space's list (BookmarkStore::Nodes,
  // pinned_ui.cc BookmarkNodes and the section's rebuild).
  std::vector<double> reads;
  std::vector<BookmarkNode> nodes;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    nodes = marks->Nodes("Default", "default-space");
    reads.push_back(MillisecondsSince(start));
  }
  ASSERT_EQ(static_cast<size_t>(rows), CountMarks(nodes));
  Report(label + " Nodes of the Space", reads);

  // kRepeats new bookmarks, for Rename and Delete below.
  std::vector<double> creates;
  std::vector<std::string> made;
  core_.api().TakeLargePolls();
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    made.push_back(marks->CreateBookmark(
        "Default", "default-space", "",
        "http://127.0.0.1:8123/new/" + std::to_string(i), "New", nullptr));
    creates.push_back(MillisecondsSince(start));
    ASSERT_FALSE(made.back().empty());
  }
  Report(label + " CreateBookmark", creates);
  ReportPolls(label + " CreateBookmark", core_.api().TakeLargePolls());

  // The seen mark of a click, on rows of the fill.
  std::vector<double> seen;
  for (const std::string& guid : SomeMarks(nodes)) {
    const Clock::time_point start = Clock::now();
    ASSERT_TRUE(marks->SetLastSeen(guid));
    seen.push_back(MillisecondsSince(start));
  }
  Report(label + " SetLastSeen", seen);

  std::vector<double> renames;
  for (const std::string& guid : made) {
    const Clock::time_point start = Clock::now();
    ASSERT_TRUE(marks->Rename(guid, "Renamed"));
    renames.push_back(MillisecondsSince(start));
  }
  Report(label + " Rename", renames);

  std::vector<double> deletes;
  for (const std::string& guid : made) {
    const Clock::time_point start = Clock::now();
    ASSERT_TRUE(marks->Delete(guid));
    deletes.push_back(MillisecondsSince(start));
  }
  Report(label + " Delete", deletes);

  // A loop of 100 creates.
  const Clock::time_point start = Clock::now();
  for (int i = 0; i < 100; ++i) {
    ASSERT_FALSE(
        marks
            ->CreateBookmark("Default", "default-space", "",
                             "http://127.0.0.1:8123/loop/" + std::to_string(i),
                             "Loop", nullptr)
            .empty());
  }
  ReportOnce(label + " 100 CreateBookmark in a loop", MillisecondsSince(start),
             "ms in all");
  EXPECT_EQ(static_cast<size_t>(rows) + 100,
            CountMarks(marks->Nodes("Default", "default-space")));
}

TEST_F(DataCoreScaleTest, DISABLED_OneSpaceOf1000) {
  MeasureOneSpace(1000);
}

TEST_F(DataCoreScaleTest, DISABLED_OneSpaceOf10000) {
  MeasureOneSpace(10000);
}

TEST_F(DataCoreScaleTest, DISABLED_OneSpaceOf50000) {
  MeasureOneSpace(50000);
}

// The Space list's read with the other rows in a second Space: the default
// Space holds 1,000 rows, the second |total| - 1,000. The family is read as a
// whole (phi_host.proto ReadSnapshot), so a write in the small Space re-reads
// every row; the controller's read is of the small Space only.
void DataCoreScaleTest::MeasureWithASecondSpace(int total) {
  const std::string label = "data core N=" + std::to_string(total) +
                            " (1000 here, the rest in a second Space)";
  Fill other;
  other.rows = total - 1000;
  FillAccount(label + " second Space", other, /*second_space=*/true);
  if (HasFatalFailure()) {
    return;
  }
  // The 1,000 rows of the default Space go in on a second open.
  Fill here;
  here.rows = 1000;
  FillAccount(label + " default Space", here);
  if (HasFatalFailure()) {
    return;
  }
  std::unique_ptr<SpaceSource> source = MeasureOpen(label);
  BookmarkStore* marks = source->Bookmarks();
  std::vector<double> reads;
  std::vector<BookmarkNode> nodes;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    nodes = marks->Nodes("Default", "default-space");
    reads.push_back(MillisecondsSince(start));
  }
  ASSERT_EQ(1000u, CountMarks(nodes));
  Report(label + " Nodes of the 1000-row Space", reads);
  std::vector<double> creates;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    ASSERT_FALSE(
        marks
            ->CreateBookmark("Default", "default-space", "",
                             "http://127.0.0.1:8123/new/" + std::to_string(i),
                             "New", nullptr)
            .empty());
    creates.push_back(MillisecondsSince(start));
  }
  Report(label + " CreateBookmark in the 1000-row Space", creates);
}

TEST_F(DataCoreScaleTest, DISABLED_ASecondSpaceAt10000) {
  MeasureWithASecondSpace(10000);
}

TEST_F(DataCoreScaleTest, DISABLED_ASecondSpaceAt50000) {
  MeasureWithASecondSpace(50000);
}

// The old store (OpenCoreSpaceSource without a host) at
// 10,000 rows, filled by its own calls (CreateFolder, CreateBookmark).
TEST_F(DataCoreScaleTest, DISABLED_TheOldStoreAt10000) {
  constexpr int kRows = 10000;
  const std::string label = "old store N=" + std::to_string(kRows);
  {
    std::unique_ptr<SpaceSource> source = OpenCoreSpaceSource(root_.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    BookmarkStore* marks = source->Bookmarks();
    const Clock::time_point start = Clock::now();
    for (int f = 0; f < kFolders; ++f) {
      const std::string folder = marks->CreateFolder(
          "Default", "default-space", "", "Scale folder " + std::to_string(f));
      ASSERT_FALSE(folder.empty());
      for (int r = 0; r < kRows / kFolders; ++r) {
        ASSERT_FALSE(marks
                         ->CreateBookmark("Default", "default-space", folder,
                                          UrlOf(f, r), TitleOf(f, r), nullptr)
                         .empty());
      }
    }
    std::printf(
        "[ MEASURE  ] %s fill: %.2f ms for %d rows and %d folders by single "
        "CreateFolder / CreateBookmark calls\n",
        label.c_str(), MillisecondsSince(start), kRows, kFolders);
  }
  // On the old store: the open and the first Nodes (it reads the
  // store on each call).
  std::vector<double> opens;
  std::unique_ptr<SpaceSource> source;
  for (int i = 0; i < kRepeats; ++i) {
    source.reset();
    const Clock::time_point start = Clock::now();
    source = OpenCoreSpaceSource(root_.string());
    const std::vector<BookmarkNode> nodes =
        source->Bookmarks()->Nodes("Default", "default-space");
    opens.push_back(MillisecondsSince(start));
    ASSERT_EQ(static_cast<size_t>(kRows), CountMarks(nodes));
  }
  Report(label + " open + first Nodes", opens);
  BookmarkStore* marks = source->Bookmarks();
  std::vector<double> reads;
  std::vector<BookmarkNode> nodes;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    nodes = marks->Nodes("Default", "default-space");
    reads.push_back(MillisecondsSince(start));
  }
  Report(label + " Nodes of the Space", reads);
  std::vector<double> creates;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    ASSERT_FALSE(
        marks
            ->CreateBookmark("Default", "default-space", "",
                             "http://127.0.0.1:8123/new/" + std::to_string(i),
                             "New", nullptr)
            .empty());
    creates.push_back(MillisecondsSince(start));
  }
  Report(label + " CreateBookmark", creates);
  std::vector<double> seen;
  for (const std::string& guid : SomeMarks(nodes)) {
    const Clock::time_point start = Clock::now();
    ASSERT_TRUE(marks->SetLastSeen(guid));
    seen.push_back(MillisecondsSince(start));
  }
  Report(label + " SetLastSeen", seen);
}

// Rows of about 1 KB until the BOOKMARKS snapshot passes 16 MiB
// (DC crates/phi-runtime/src/host/wire.rs MAX_MESSAGE_BYTES; the client's
// codec refuses a larger message, datacore/codec/wire.h kMaxMessageBytes).
// Records what the source then shows; nothing is asserted about it.
TEST_F(DataCoreScaleTest, DISABLED_ASnapshotOverTheLimit) {
  constexpr int kRows = 18000;  // About 18 MB of rows.
  Fill fill;
  fill.rows = kRows;
  fill.title = [](int folder, int row) {
    return TitleOf(folder, row) + std::string(170, 't');
  };
  fill.url = [](int folder, int row) {
    return UrlOf(folder, row) + "&pad=" + std::string(790, 'p');
  };
  FillAccount("over the limit", fill);
  if (HasFatalFailure()) {
    return;
  }
  core_.api().TakeLargest();
  testing::internal::CaptureStderr();
  const Clock::time_point start = Clock::now();
  std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
  const double took = MillisecondsSince(start);
  const std::string log = testing::internal::GetCapturedStderr();
  ReportOnce("over the limit open", took, "ms");
  ReportLargest("over the limit open", core_.api().TakeLargest());
  std::printf(
      "[ OBSERVE  ] over the limit: OpenFailure %s, %zu Spaces, %zu "
      "rows listed, Usable %d\n",
      source->OpenFailure() == StoreOpenFailure::kNone       ? "kNone"
      : source->OpenFailure() == StoreOpenFailure::kNewerApp ? "kNewerApp"
                                                             : "kOther",
      source->LoadSpaces().size(),
      source->Bookmarks()->Nodes("Default", "default-space").size(),
      source->Bookmarks()->Usable() ? 1 : 0);
  testing::internal::CaptureStderr();
  const std::string id = source->Bookmarks()->CreateBookmark(
      "Default", "default-space", "", "http://127.0.0.1:8123/after", "After",
      nullptr);
  const std::string write_log = testing::internal::GetCapturedStderr();
  std::printf("[ OBSERVE  ] over the limit: a create afterwards %s\n",
              id.empty() ? "returned no id" : "returned an id");
  std::printf("[ OBSERVE  ] over the limit: stderr of the open:\n%s",
              log.c_str());
  std::printf("[ OBSERVE  ] over the limit: stderr of the create:\n%s",
              write_log.c_str());
}

// --- The store's close, and its reopen after a kill ---
//
// At 1,000, 10,000 and 50,000 bookmarks (plus a few Spaces, pins and rules),
// kRuns times each: the clean close the exit asks for (MountRegistry::
// CloseAll, the call of CloseDataCoreMountsAtExit, here without the exit's
// limit, so that a close longer than kDataCoreExitWaitMs is measured too),
// the reopen after it, and the reopen after the process that held the
// mount was killed at a KillPoint. Every row that process wrote is looked
// for after the reopen.

constexpr int kRuns = 3;
// What the helper writes before it is killed: one ImportBookmarks chunk,
// then single creates (each waits for the core's answer and the re-read).
constexpr int kKillRows = 1000;
constexpr int kMarkers = 20;
// Bounds of the test's own waits (a broken test ends; not product code):
// each line of the helper, and the clean close without the exit's limit.
constexpr int kHelperLineBoundMs = 300000;
constexpr auto kCloseBound = std::chrono::minutes(5);

constexpr char kHelperDirEnv[] = "PHI_DATA_CORE_KILL_HELPER_DIR";
constexpr char kHelperFdEnv[] = "PHI_DATA_CORE_KILL_HELPER_FD";
constexpr char kHelperPointEnv[] = "PHI_DATA_CORE_KILL_HELPER_POINT";
constexpr char kHelperRunEnv[] = "PHI_DATA_CORE_KILL_HELPER_RUN";
// The descriptor the helper writes its lines to.
constexpr int kHelperFd = 3;

// When the helper is killed.
enum class KillPoint {
  // (a) Right after its last write was answered.
  kAfterTheWrite,
  // Right after the close was asked for (begin_close), before it can end:
  // the close the exit's wait would leave unfinished on a slower machine.
  kDuringTheClose,
  // (b) After the exit's own wait (CloseAll with WaitForExit, at most
  // kDataCoreExitWaitMs), whether or not the close had ended by then.
  kAfterTheExitWait,
};
constexpr KillPoint kKillPoints[] = {KillPoint::kAfterTheWrite,
                                     KillPoint::kAfterTheExitWait,
                                     KillPoint::kDuringTheClose};

// The value of kHelperPointEnv.
std::string EnvValueOf(KillPoint point) {
  return std::to_string(static_cast<int>(point));
}

const char* LabelOf(KillPoint point) {
  switch (point) {
    case KillPoint::kAfterTheWrite:
      return "3a. killed after the last write";
    case KillPoint::kDuringTheClose:
      return "3c. killed right after begin_close";
    case KillPoint::kAfterTheExitWait:
      return "3b. killed after the exit's wait";
  }
  return "";
}

std::string KillPrefix(int run) {
  return "http://127.0.0.1:8123/kill/r" + std::to_string(run) + "/";
}
std::string MarkerUrl(int run, int i) {
  return KillPrefix(run) + "m" + Padded(i, 3);
}
std::string BulkUrl(int run, int i) {
  return KillPrefix(run) + "b" + Padded(i, 5);
}

// The ms from |from| to |to|, nullopt when either was not seen.
std::optional<double> MsBetween(const std::optional<Clock::time_point>& from,
                                const std::optional<Clock::time_point>& to) {
  if (!from || !to) {
    return std::nullopt;
  }
  return std::chrono::duration<double, std::milli>(*to - *from).count();
}

// min / median / max in ms of |values|;
// a time that was not seen is counted, not averaged in.
void ReportSpread(const std::string& what,
                  const std::vector<std::optional<double>>& values) {
  std::vector<double> seen;
  for (const std::optional<double>& value : values) {
    if (value) {
      seen.push_back(*value);
    }
  }
  if (seen.empty()) {
    std::printf("[ MEASURE  ] %s: not seen in %zu runs\n", what.c_str(),
                values.size());
    return;
  }
  const double median = SortedMedian(seen);
  std::printf(
      "[ MEASURE  ] %s: min %.2f, median %.2f, max %.2f ms (%zu runs, %zu "
      "not seen)\n",
      what.c_str(), seen.front(), median, seen.back(), values.size(),
      values.size() - seen.size());
}

const char* CloseReportName(host_v1::CloseReport report) {
  switch (report) {
    case host_v1::CloseReport::kClean:
      return "CLEAN";
    case host_v1::CloseReport::kUnclean:
      return "UNCLEAN";
    case host_v1::CloseReport::kNotMounted:
      return "NOT_MOUNTED";
    case host_v1::CloseReport::kPoisoned:
      return "POISONED";
    case host_v1::CloseReport::kUnspecified:
      break;
  }
  return "none";
}

// One line to the parent.
bool WriteLine(int fd, const std::string& line) {
  const std::string text = line + "\n";
  return write(fd, text.data(), text.size()) ==
         static_cast<ssize_t>(text.size());
}

// The next line from |fd| within kHelperLineBoundMs; nullopt at the end of
// the file (the helper died) or when the bound is reached.
std::optional<std::string> ReadLine(int fd) {
  std::string line;
  const Clock::time_point start = Clock::now();
  for (;;) {
    const int left =
        kHelperLineBoundMs - static_cast<int>(MillisecondsSince(start));
    pollfd ready = {fd, POLLIN, 0};
    if (left <= 0 || poll(&ready, 1, left) != 1) {
      return std::nullopt;
    }
    char c = 0;
    if (read(fd, &c, 1) != 1) {
      return std::nullopt;
    }
    if (c == '\n') {
      return line;
    }
    line.push_back(c);
  }
}

// The helper: this test binary itself, started by exec with |env|
// (AnAccountOfAKilledProcessOpensAgain in data_core_real_mount_unittest.cc
// does the same: never a fork into the core without exec). Its lines
// arrive on the returned descriptor; -1 when it could not be started.
int StartHelper(const std::vector<std::string>& env, pid_t* pid) {
  std::error_code error;
  const std::string self = fs::read_symlink("/proc/self/exe", error).string();
  int fds[2] = {-1, -1};
  if (error || pipe2(fds, O_CLOEXEC) != 0) {
    return -1;
  }
  if (fds[1] == kHelperFd) {
    // dup2 onto itself would keep FD_CLOEXEC (older glibc): move it away.
    const int moved = fcntl(fds[1], F_DUPFD_CLOEXEC, kHelperFd + 1);
    close(fds[1]);
    fds[1] = moved;
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, fds[1], kHelperFd);
  std::vector<std::string> strings = env;
  std::vector<char*> envp;
  // Not the parent's gtest settings (a shard or an output file).
  for (char** var = environ; *var; ++var) {
    if (std::string_view(*var).substr(0, 6) != "GTEST_") {
      envp.push_back(*var);
    }
  }
  for (std::string& var : strings) {
    envp.push_back(var.data());
  }
  envp.push_back(nullptr);
  std::string also = "--gtest_also_run_disabled_tests";
  std::string filter =
      std::string("--gtest_filter=DataCoreScaleTest.") + kHelperTestName;
  std::vector<char*> argv = {const_cast<char*>(self.c_str()), also.data(),
                             filter.data(), nullptr};
  const int spawned = posix_spawn(pid, self.c_str(), &actions, nullptr,
                                  argv.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (spawned != 0) {
    close(fds[0]);
    return -1;
  }
  return fds[0];
}

// An ExitWait that does not give up at the exit's limit: it waits up to
// the test's kCloseBound (true when all ended).
bool WaitWithoutTheExitLimit(std::unique_lock<std::mutex>& lock,
                             std::condition_variable& changed,
                             const std::function<bool()>& all_ended,
                             uint32_t /*wait_ms*/) {
  return changed.wait_for(lock, kCloseBound, all_ended);
}

// An ExitWait that does not wait: the close is only asked for.
bool DoNotWait(std::unique_lock<std::mutex>& /*lock*/,
               std::condition_variable& /*changed*/,
               const std::function<bool()>& all_ended,
               uint32_t /*wait_ms*/) {
  return all_ended();
}

// The helper of KillAndReopen: opens the account in kHelperDirEnv, writes
// kMarkers single bookmarks and one ImportBookmarks chunk of kKillRows (with
// kHelperRunEnv's URLs) and says "written". At kDuringTheClose it then asks
// for the close and says "closing"; at kAfterTheExitWait it closes as the
// browser's exit does and says how it went. Then it waits to be killed.
// Skipped unless the parent started it.
TEST_F(DataCoreScaleTest, DISABLED_HelperForTheKill) {
  const char* dir = getenv(kHelperDirEnv);
  const char* fd_text = getenv(kHelperFdEnv);
  const char* point_text = getenv(kHelperPointEnv);
  const char* run_text = getenv(kHelperRunEnv);
  if (!dir || !fd_text || !point_text || !run_text) {
    GTEST_SKIP() << "the helper of the kill tests";
  }
  // Never outlive the test that started this process.
  prctl(PR_SET_PDEATHSIG, SIGKILL);
  if (getppid() == 1) {
    _exit(1);
  }
  const int fd = atoi(fd_text);
  const int run = atoi(run_text);
  const std::string_view point = point_text;
  std::unique_ptr<SpaceSource> source = core_.Open(dir);
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  BookmarkStore* store = source->Bookmarks();
  ASSERT_FALSE(store
                   ->CreateBookmark("Default", "default-space", "",
                                    MarkerUrl(run, 0), "Marker", nullptr)
                   .empty());
  // The chunk goes into a folder of its own: a top level of thousands of
  // rows makes each later single write slow (seen in a first run of this
  // test), which is not what is measured here.
  host_v1::Command folder_command;
  host_v1::ImportBookmarks& folder =
      folder_command.kind.emplace<host_v1::Command::kImportBookmarks>();
  folder.destination.emplace().owner = DefaultSpaceOwner();
  folder.destination->parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  host_v1::ImportedRow& folder_row = folder.rows.emplace_back();
  folder_row.kind.emplace<host_v1::ImportedRow::kFolder>("Kill run " +
                                                         std::to_string(run));
  folder_row.source = 1;
  const std::optional<std::vector<std::string>> folder_id =
      Imported(core_.api().Execute(std::move(folder_command)));
  const std::vector<std::string> folder_ids =
      folder_id.value_or(std::vector<std::string>());
  ASSERT_EQ(1u, folder_ids.size());
  host_v1::Command command;
  host_v1::ImportBookmarks& import =
      command.kind.emplace<host_v1::Command::kImportBookmarks>();
  import.destination.emplace().owner = DefaultSpaceOwner();
  import.destination->parent.emplace<host_v1::BookmarkDestination::kFolder>(
      folder_ids.front());
  for (int i = 0; i < kKillRows; ++i) {
    host_v1::ImportedRow& row = import.rows.emplace_back();
    host_v1::ImportedBookmark& mark =
        row.kind.emplace<host_v1::ImportedRow::kBookmark>();
    mark.url.emplace().kind.emplace<host_v1::UrlInput::kSerialized>(
        BulkUrl(run, i));
    mark.title = "Bulk";
    mark.empty_title = host_v1::EmptyTitle::kUseUrl;
    row.source = 1;
  }
  ASSERT_TRUE(Imported(core_.api().Execute(std::move(command))));
  for (int i = 1; i < kMarkers; ++i) {
    ASSERT_FALSE(store
                     ->CreateBookmark("Default", "default-space", "",
                                      MarkerUrl(run, i), "Marker", nullptr)
                     .empty());
  }
  ASSERT_TRUE(WriteLine(fd, "written"));
  if (point == EnvValueOf(KillPoint::kDuringTheClose)) {
    const bool ended = core_.registry().CloseAll(&DoNotWait);
    ASSERT_TRUE(WriteLine(fd, ended ? "closed at once" : "closing"));
  } else if (point == EnvValueOf(KillPoint::kAfterTheExitWait)) {
    const Clock::time_point start = Clock::now();
    const bool closed = core_.registry().CloseAll(&data_core::WaitForExit);
    char line[64];
    std::snprintf(line, sizeof(line), "%s %.2f", closed ? "closed" : "open",
                  MillisecondsSince(start));
    ASSERT_TRUE(WriteLine(fd, line));
  }
  for (;;) {
    pause();
  }
}

void DataCoreScaleTest::AddSpacesPinsAndRules() {
  std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  std::vector<UrlRuleEdit> rules;
  for (int i = 0; i < 3; ++i) {
    SpaceInfo space = NewSpace("Extra " + std::to_string(i), "");
    space.profile_id = "Default";
    const std::string id = source->CreateSpace(space, "");
    ASSERT_FALSE(id.empty());
    UrlRuleEdit rule;
    rule.space_id = id;
    rule.host = "rule" + std::to_string(i) + ".test";
    rules.push_back(rule);
  }
  ASSERT_TRUE(source->UrlRules()->ApplyEdits(rules, {}));
  for (int i = 0; i < 5; ++i) {
    ASSERT_FALSE(
        source->Pins()
            ->CreatePin("Default", "default-space",
                        "http://127.0.0.1:8123/pin/" + std::to_string(i), "Pin")
            .empty());
  }
  source.reset();
  core_.Settle();
}

// The helper holds the account, writes, and is killed at |point|;
// the account is opened again here and every row the helper wrote is looked
// for. |rows_before| is the number of bookmarks before the helper.
void DataCoreScaleTest::KillAndReopen(const std::string& label,
                                      KillPoint point,
                                      int run,
                                      size_t rows_before,
                                      KillTimes* times) {
  pid_t pid = 0;
  const int fd =
      StartHelper({std::string(kHelperDirEnv) + "=" + root_.string(),
                   std::string(kHelperFdEnv) + "=" + std::to_string(kHelperFd),
                   std::string(kHelperPointEnv) + "=" + EnvValueOf(point),
                   std::string(kHelperRunEnv) + "=" + std::to_string(run)},
                  &pid);
  ASSERT_LE(0, fd) << "the helper could not be started";
  const std::optional<std::string> written = ReadLine(fd);
  const std::optional<std::string> then =
      written && point != KillPoint::kAfterTheWrite ? ReadLine(fd)
                                                    : std::nullopt;
  close(fd);
  kill(pid, SIGKILL);
  int status = 0;
  ASSERT_EQ(pid, waitpid(pid, &status, 0));
  // The helper's own fixture directory (its TearDown never ran).
  std::error_code error;
  fs::remove_all(FixtureDirectory(pid, kHelperTestName), error);
  ASSERT_EQ(std::optional<std::string>("written"), written)
      << "the helper died or did not write";
  EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
  if (point != KillPoint::kAfterTheWrite) {
    ASSERT_TRUE(then.has_value()) << "the helper did not report its close";
    std::printf("[ OBSERVE  ] %s %s run %d: the helper said \"%s\"\n",
                label.c_str(), LabelOf(point), run, then->c_str());
    if (point == KillPoint::kAfterTheExitWait) {
      const bool closed = then->rfind("closed ", 0) == 0;
      times->exit_wait_closed += closed ? 1 : 0;
      times->exit_wait.push_back(
          std::strtod(then->c_str() + then->find(' ') + 1, nullptr));
    }
  }

  core_.api().TakeTimeline();
  const Clock::time_point start = Clock::now();
  std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
  times->reopen.push_back(MillisecondsSince(start));
  const TappedCoreApi::Timeline timeline = core_.api().TakeTimeline();
  times->ready.push_back(MsBetween(timeline.open, timeline.ready));
  times->verification_rows =
      std::max(times->verification_rows, timeline.verification_rows);
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  const std::vector<BookmarkNode> nodes =
      source->Bookmarks()->Nodes("Default", "default-space");
  EXPECT_EQ(rows_before + kKillRows + kMarkers, CountMarks(nodes))
      << "rows before the kill are missing";
  std::vector<std::string> wanted;
  wanted.reserve(kMarkers + kKillRows);
  for (int i = 0; i < kMarkers; ++i) {
    wanted.push_back(MarkerUrl(run, i));
  }
  for (int i = 0; i < kKillRows; ++i) {
    wanted.push_back(BulkUrl(run, i));
  }
  std::vector<std::string> found;
  for (const BookmarkNode& node : nodes) {
    if (node.url.rfind(KillPrefix(run), 0) == 0) {
      found.push_back(node.url);
    }
  }
  std::sort(wanted.begin(), wanted.end());
  std::sort(found.begin(), found.end());
  EXPECT_EQ(wanted, found) << "the helper's rows after the reopen";
  source.reset();
  core_.Settle();
}

void DataCoreScaleTest::MeasureCloseAndKill(int rows) {
  const std::string label = "D17 N=" + std::to_string(rows);
  Fill fill;
  fill.rows = rows;
  FillAccount(label, fill);
  if (HasFatalFailure()) {
    return;
  }
  AddSpacesPinsAndRules();
  if (HasFatalFailure()) {
    return;
  }

  // The reopen after a clean close, then the clean close.
  KillTimes clean;
  std::vector<std::optional<double>> close_alls;
  std::vector<std::optional<double>> to_closed;
  std::vector<std::optional<double>> to_joined;
  int within_exit_wait = 0;
  for (int i = 0; i < kRuns; ++i) {
    core_.api().TakeTimeline();
    Clock::time_point start = Clock::now();
    std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
    clean.reopen.push_back(MillisecondsSince(start));
    const TappedCoreApi::Timeline opened = core_.api().TakeTimeline();
    clean.ready.push_back(MsBetween(opened.open, opened.ready));
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    start = Clock::now();
    ASSERT_TRUE(core_.registry().CloseAll(&WaitWithoutTheExitLimit))
        << "the close did not end within the test's bound";
    const double took = MillisecondsSince(start);
    close_alls.push_back(took);
    within_exit_wait += took <= kDataCoreExitWaitMs ? 1 : 0;
    const TappedCoreApi::Timeline closed = core_.api().TakeTimeline();
    to_closed.push_back(MsBetween(closed.begin_close, closed.closed));
    to_joined.push_back(MsBetween(closed.begin_close, closed.joined));
    std::printf(
        "[ OBSERVE  ] %s clean run %d: open scan %d progress events (%llu "
        "rows at most), close %s, close scan %d progress events (%llu rows "
        "at most)\n",
        label.c_str(), i, opened.verification_events,
        static_cast<unsigned long long>(opened.verification_rows),
        CloseReportName(closed.report), closed.closing_events,
        static_cast<unsigned long long>(closed.closing_rows));
    source.reset();
    core_.Settle();
  }
  ReportSpread(label + " 1. clean close: CloseAll (the exit's call)",
               close_alls);
  ReportSpread(label + " 1. clean close: begin_close to Closed", to_closed);
  ReportSpread(label + " 1. clean close: begin_close to join_close", to_joined);
  std::printf("[ MEASURE  ] %s 1. clean close within %u ms: %d of %d\n",
              label.c_str(), kDataCoreExitWaitMs, within_exit_wait, kRuns);
  ReportSpread(label + " 2. clean reopen: open + first read", clean.reopen);
  ReportSpread(label + " 2. clean reopen: open to MountReady", clean.ready);

  // The kill, each run on a copy of the store as it is now (closed cleanly
  // above), so that every run starts from |rows|.
  const fs::path copy = CleanCopy();
  fs::copy(root_, copy, fs::copy_options::recursive);
  int run = 0;
  for (const KillPoint point : kKillPoints) {
    KillTimes times;
    for (int i = 0; i < kRuns; ++i) {
      fs::remove_all(root_);
      fs::copy(copy, root_, fs::copy_options::recursive);
      KillAndReopen(label, point, run++, static_cast<size_t>(rows), &times);
      if (HasFatalFailure()) {
        return;
      }
    }
    const std::string what = label + " " + LabelOf(point);
    ReportSpread(what + ": reopen + first read", times.reopen);
    ReportSpread(what + ": open to MountReady", times.ready);
    std::printf("[ OBSERVE  ] %s: open scan of %llu rows at most\n",
                what.c_str(),
                static_cast<unsigned long long>(times.verification_rows));
    if (point == KillPoint::kAfterTheExitWait) {
      ReportSpread(what + ": the helper's close after its writes",
                   times.exit_wait);
      std::printf(
          "[ MEASURE  ] %s: the close ended within the wait in %d of %d\n",
          what.c_str(), times.exit_wait_closed, kRuns);
    }
  }
}

TEST_F(DataCoreScaleTest, DISABLED_CloseAndKillAt1000) {
  MeasureCloseAndKill(1000);
}

TEST_F(DataCoreScaleTest, DISABLED_CloseAndKillAt10000) {
  MeasureCloseAndKill(10000);
}

TEST_F(DataCoreScaleTest, DISABLED_CloseAndKillAt50000) {
  MeasureCloseAndKill(50000);
}

// What one write costs by the number of SIBLINGS under
// its parent, the store's total held at about kSiblingTotal rows. The
// default Space's top level holds kFolders folders and S - kFolders
// bookmarks; the other rows sit in the folders.
//
//   out/x64/phi_client_tests --gtest_also_run_disabled_tests \
//     --gtest_filter='DataCoreScaleTest.DISABLED_Siblings*:DataCoreScaleTest.DISABLED_PinsOneByOne'
//
// With PHI_DATA_CORE_KEEP_SIBLINGS_STORE=<new directory>, MeasureSiblings
// copies the filled account there, so that the stored ranks (tab_rows.rank) can
// be read afterwards with sqlite3.

constexpr int kSiblingTotal = 10000;

// The split of one traced write (TappedCoreApi::Traffic), in ms.
struct WriteSplit {
  double before_submit = 0;  // the call's start to its ExecuteCommand submit
  double core_answer = 0;    // that submit to the poll that returned its
                             // Completed
  double to_read = 0;        // that poll's return to the ReadSnapshot submit
  double snapshot = 0;       // the read's submit to the return of the poll
                             // that returned the snapshot (the core reads,
                             // converts and encodes it; not separable from
                             // the outside)
  double after = 0;          // the snapshot's return to the call's return (the
                             // client's decode, model rebuild and notices)
  size_t snapshot_bytes = 0;
};

using Traffic = TappedCoreApi::Traffic;

double MsFromTo(Clock::time_point from, Clock::time_point to) {
  return std::chrono::duration<double, std::milli>(to - from).count();
}

// The split of the one write of |traffic|; nullopt when a step was not seen
// (no execute, no answer, no re-read or no snapshot of kSmallEvent bytes
// or more). The answer is found by its ticket and the later steps by time,
// not by their place in the list (see Traffic::start). The mount may ask
// for the re-read on the core's Changed, just before the Completed is
// polled: step c is then negative.
std::optional<WriteSplit> SplitOf(const std::vector<Traffic>& traffic,
                                  Clock::time_point start,
                                  Clock::time_point end) {
  const auto find = [&](auto matches) -> std::optional<size_t> {
    for (size_t i = 0; i < traffic.size(); ++i) {
      if (matches(traffic[i])) {
        return i;
      }
    }
    return std::nullopt;
  };
  const std::optional<size_t> execute =
      find([](const Traffic& t) { return t.kind == Traffic::Kind::kExecute; });
  if (!execute) {
    return std::nullopt;
  }
  const uint64_t ticket = traffic[*execute].ticket;
  const std::optional<size_t> answer = find([&](const Traffic& t) {
    return t.kind == Traffic::Kind::kCompleted && t.ticket == ticket;
  });
  if (!answer) {
    return std::nullopt;
  }
  const Clock::time_point executed = traffic[*execute].start;
  const std::optional<size_t> read = find([&](const Traffic& t) {
    return t.kind == Traffic::Kind::kRead && t.start >= executed;
  });
  if (!read) {
    return std::nullopt;
  }
  const Clock::time_point asked = traffic[*read].start;
  const std::optional<size_t> snapshot = find([&](const Traffic& t) {
    return t.kind == Traffic::Kind::kLarge && t.end >= asked;
  });
  if (!snapshot) {
    return std::nullopt;
  }
  WriteSplit split;
  split.before_submit = MsFromTo(start, traffic[*execute].start);
  split.core_answer = MsFromTo(traffic[*execute].start, traffic[*answer].end);
  split.to_read = MsFromTo(traffic[*answer].end, traffic[*read].start);
  split.snapshot = MsFromTo(traffic[*read].start, traffic[*snapshot].end);
  split.after = MsFromTo(traffic[*snapshot].end, end);
  split.snapshot_bytes = traffic[*snapshot].bytes;
  return split;
}

// Times |write| kRepeats times (|write| returns false on a refusal) with
// its traffic traced, and reports the whole call and its split.
void MeasureWrites(TappedCoreApi& api,
                   const std::string& what,
                   const std::function<bool(int)>& write) {
  std::vector<double> calls;
  std::vector<double> before;
  std::vector<double> answers;
  std::vector<double> to_read;
  std::vector<double> snapshots;
  std::vector<double> after;
  size_t bytes = 0;
  int unsplit = 0;
  for (int i = 0; i < kRepeats; ++i) {
    api.Trace(true);
    const Clock::time_point start = Clock::now();
    const bool written = write(i);
    const Clock::time_point end = Clock::now();
    const std::vector<Traffic> traffic = api.TakeTraffic();
    api.Trace(false);
    ASSERT_TRUE(written) << what << " was refused at call " << i;
    calls.push_back(MsFromTo(start, end));
    const std::optional<WriteSplit> split = SplitOf(traffic, start, end);
    if (!split) {
      ++unsplit;
      continue;
    }
    before.push_back(split->before_submit);
    answers.push_back(split->core_answer);
    to_read.push_back(split->to_read);
    snapshots.push_back(split->snapshot);
    after.push_back(split->after);
    bytes = std::max(bytes, split->snapshot_bytes);
  }
  Report(what + " (whole call)", calls);
  if (answers.empty()) {
    std::printf("[ MEASURE  ] %s: no call could be split\n", what.c_str());
    return;
  }
  Report(what + " | a. call to submit", before);
  Report(what + " | b. core answer (submit to Completed)", answers);
  Report(what + " | c. answer to re-read submit", to_read);
  Report(what + " | d. re-read (submit to snapshot)", snapshots);
  Report(what + " | e. snapshot to return (decode, model)", after);
  std::printf(
      "[ MEASURE  ] %s: largest snapshot %zu bytes, %d calls not split\n",
      what.c_str(), bytes, unsplit);
}

// The Outcome of |completed|, null when it has none.
const host_v1::Outcome* OutcomeOf(
    const std::optional<host_v1::Completed>& completed) {
  return completed
             ? std::get_if<host_v1::Completed::kOutcome>(&completed->result)
             : nullptr;
}
// The result would point into a temporary.
const host_v1::Outcome* OutcomeOf(std::optional<host_v1::Completed>&&) = delete;

// Appends a bookmark row of |url| and |title| to |import|.
void AddImportedMark(host_v1::ImportBookmarks& import,
                     const std::string& url,
                     const std::string& title) {
  host_v1::ImportedRow& row = import.rows.emplace_back();
  host_v1::ImportedBookmark& mark =
      row.kind.emplace<host_v1::ImportedRow::kBookmark>();
  mark.url.emplace().kind.emplace<host_v1::UrlInput::kSerialized>(url);
  mark.title = title;
  mark.empty_title = host_v1::EmptyTitle::kUseUrl;
  row.source = 1;
}

// Times the core alone (|command(i)| submitted beside the source, which
// does not read meanwhile) kRepeats times.
void MeasureCoreOnly(TappedCoreApi& api,
                     const std::string& what,
                     const std::function<host_v1::Command(int)>& command) {
  std::vector<double> times;
  for (int i = 0; i < kRepeats; ++i) {
    const Clock::time_point start = Clock::now();
    const std::optional<host_v1::Completed> completed = api.Execute(command(i));
    times.push_back(MillisecondsSince(start));
    const host_v1::Outcome* outcome = OutcomeOf(completed);
    ASSERT_TRUE(outcome && outcome->kind.index() != host_v1::Outcome::kRejected)
        << what << " was refused at call " << i;
  }
  Report(what + " (core only, no re-read)", times);
}

host_v1::BookmarkDestination TopOfTheDefaultSpace() {
  host_v1::BookmarkDestination destination;
  destination.owner = DefaultSpaceOwner();
  destination.parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  return destination;
}

host_v1::Command CreateAtTheTop(const std::string& url,
                                std::optional<int64_t> index) {
  host_v1::Command command;
  host_v1::CreateBookmark& create =
      command.kind.emplace<host_v1::Command::kCreateBookmark>();
  create.url.emplace().kind.emplace<host_v1::UrlInput::kSerialized>(url);
  create.title = "Top";
  create.empty_title = host_v1::EmptyTitle::kUseUrl;
  create.destination = TopOfTheDefaultSpace();
  create.index = index;
  return command;
}

std::string TopUrl(int row) {
  return "http://127.0.0.1:8123/top/page-" + Padded(row, 6) + "?ref=m";
}

// Adds |marks| bookmarks to the top level of the default Space of the
// mount |api| opened last: by ImportBookmarks chunks of kChunkRows, or one
// CreateBookmark each. Returns the time in ms, nullopt on a refusal.
std::optional<double> FillTheTop(TappedCoreApi& api,
                                 int marks,
                                 bool one_by_one) {
  const Clock::time_point start = Clock::now();
  if (one_by_one) {
    Clock::time_point bucket = Clock::now();
    int bucket_first = 0;
    for (int r = 0; r < marks; ++r) {
      const std::optional<host_v1::Completed> completed =
          api.Execute(CreateAtTheTop(TopUrl(r), std::nullopt));
      const host_v1::Outcome* outcome = OutcomeOf(completed);
      if (!outcome || outcome->kind.index() != host_v1::Outcome::kCreated) {
        return std::nullopt;
      }
      if (r + 1 == marks || (r + 1) % kChunkRows == 0) {
        std::printf(
            "[ MEASURE  ] CreateBookmark one by one into a top level of %d to "
            "%d rows: %.3f ms per row\n",
            kFolders + bucket_first, kFolders + r,
            MillisecondsSince(bucket) / (r + 1 - bucket_first));
        bucket = Clock::now();
        bucket_first = r + 1;
      }
    }
    return MillisecondsSince(start);
  }
  for (int first = 0; first < marks; first += kChunkRows) {
    host_v1::Command command;
    host_v1::ImportBookmarks& import =
        command.kind.emplace<host_v1::Command::kImportBookmarks>();
    import.destination = TopOfTheDefaultSpace();
    const int rows = std::min(marks - first, kChunkRows);
    for (int r = first; r < first + rows; ++r) {
      AddImportedMark(import, TopUrl(r), "Top");
    }
    const Clock::time_point chunk = Clock::now();
    if (!Imported(api.Execute(std::move(command)))) {
      return std::nullopt;
    }
    const double took = MillisecondsSince(chunk);
    std::printf(
        "[ MEASURE  ] ImportBookmarks of %d rows into a top level of %d "
        "rows: %.2f ms (%.3f ms per row)\n",
        rows, kFolders + first, took, took / rows);
  }
  return MillisecondsSince(start);
}

// The guids of the top level of the default Space, in order.
std::vector<std::string> TopLevel(BookmarkStore* marks) {
  std::vector<std::string> top;
  for (const BookmarkNode& node : marks->Nodes("Default", "default-space")) {
    if (node.parent.empty()) {
      top.push_back(node.guid);
    }
  }
  return top;
}

void DataCoreScaleTest::MeasureSiblings(int siblings, TopFill how) {
  const bool one_by_one = how == TopFill::kOneByOne;
  const std::string label = "siblings S=" + std::to_string(siblings) +
                            (one_by_one ? " (one by one)" : " (imported)");
  const int top_marks = siblings - kFolders;
  const int in_folders = (kSiblingTotal - top_marks) / kFolders * kFolders;
  {
    std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    Fill fill;
    fill.owner = DefaultSpaceOwner();
    fill.rows = in_folders;
    const Clock::time_point start = Clock::now();
    ASSERT_NE(0, FillStore(core_.api(), fill));
    const double folders_took = MillisecondsSince(start);
    const std::optional<double> top_took =
        FillTheTop(core_.api(), top_marks, one_by_one);
    ASSERT_TRUE(top_took) << "a top-level row was refused";
    const double top_ms = top_took.value_or(0);
    std::printf(
        "[ MEASURE  ] %s fill: %d rows in %d folders (%.2f ms), %d "
        "bookmarks at the top level (%.2f ms, %.2f ms per row)\n",
        label.c_str(), in_folders, kFolders, folders_took, top_marks, top_ms,
        top_ms / top_marks);
  }
  core_.Settle();
  // To read the stored ranks afterwards (sqlite3 on the copy's store).
  if (const char* keep = getenv("PHI_DATA_CORE_KEEP_SIBLINGS_STORE")) {
    fs::copy(root_, keep, fs::copy_options::recursive);
  }
  std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  BookmarkStore* marks = source->Bookmarks();
  const std::vector<std::string> top = TopLevel(marks);
  ASSERT_EQ(static_cast<size_t>(siblings), top.size());
  ReportLargest(label + " open", core_.api().TakeLargest());

  // Through the client, as the controller writes.
  std::vector<std::string> made;
  MeasureWrites(core_.api(), label + " CreateBookmark at the end", [&](int i) {
    made.push_back(marks->CreateBookmark(
        "Default", "default-space", "",
        "http://127.0.0.1:8123/new/" + std::to_string(i), "New", nullptr));
    return !made.back().empty();
  });
  ASSERT_FALSE(HasFatalFailure());
  MeasureWrites(core_.api(), label + " CreateFolder at the end", [&](int i) {
    return !marks
                ->CreateFolder("Default", "default-space", "",
                               "New folder " + std::to_string(i))
                .empty();
  });
  ASSERT_FALSE(HasFatalFailure());
  // The first bookmarks of the top level (after the kFolders folders), each
  // to its end (the same parent).
  MeasureWrites(
      core_.api(), label + " Move to the end of its parent",
      [&](int i) { return marks->Move("Default", top[kFolders + i], ""); });
  ASSERT_FALSE(HasFatalFailure());
  MeasureWrites(core_.api(), label + " Delete",
                [&](int i) { return marks->Delete(made[i]); });
  ASSERT_FALSE(HasFatalFailure());

  // The core alone: the same append, and what the client does not ask for
  // (an index).
  MeasureCoreOnly(core_.api(), label + " CreateBookmark at the end", [](int i) {
    return CreateAtTheTop("http://127.0.0.1:8123/core/" + std::to_string(i),
                          std::nullopt);
  });
  ASSERT_FALSE(HasFatalFailure());
  MeasureCoreOnly(core_.api(), label + " CreateBookmark at the front",
                  [](int i) {
                    return CreateAtTheTop(
                        "http://127.0.0.1:8123/front/" + std::to_string(i), 0);
                  });
  ASSERT_FALSE(HasFatalFailure());
  MeasureCoreOnly(
      core_.api(), label + " Move to the front of its parent", [&](int i) {
        host_v1::Command command;
        host_v1::MoveBookmarks& move =
            command.kind.emplace<host_v1::Command::kMoveBookmarks>();
        move.ids = {top[top.size() - 1 - i]};
        move.source = DefaultSpaceOwner();
        move.destination = TopOfTheDefaultSpace();
        move.index = 0;
        return command;
      });
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOf100) {
  MeasureSiblings(100, TopFill::kImported);
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOf1000) {
  MeasureSiblings(1000, TopFill::kImported);
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOf2000) {
  MeasureSiblings(2000, TopFill::kImported);
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOf3000) {
  MeasureSiblings(3000, TopFill::kImported);
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOf5000) {
  MeasureSiblings(5000, TopFill::kImported);
}

// The top-level rows made one by one instead of imported.
TEST_F(DataCoreScaleTest, DISABLED_SiblingsOneByOneOf1000) {
  MeasureSiblings(1000, TopFill::kOneByOne);
}

TEST_F(DataCoreScaleTest, DISABLED_SiblingsOneByOneOf2000) {
  MeasureSiblings(2000, TopFill::kOneByOne);
}

// The kill tests' sequence of writes: one CreateBookmark at the top level,
// an ImportBookmarks of kKillRows rows at the top level submitted beside
// the open source, then kRepeats more CreateBookmark (the measured ones);
// three runs on one store, each closed cleanly (the kill tests kill their
// helper instead).
TEST_F(DataCoreScaleTest, DISABLED_SiblingsAsTheKillTestsWrite) {
  Fill fill;
  fill.rows = 1000;
  FillAccount("as D17 wrote", fill);
  ASSERT_FALSE(HasFatalFailure());
  AddSpacesPinsAndRules();
  ASSERT_FALSE(HasFatalFailure());
  for (int run = 1; run <= 3; ++run) {
    const std::string label = "as D17 wrote, run " + std::to_string(run);
    std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    BookmarkStore* marks = source->Bookmarks();
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", "default-space", "",
                                      MarkerUrl(run, 0), "Marker", nullptr)
                     .empty());
    host_v1::Command command;
    host_v1::ImportBookmarks& import =
        command.kind.emplace<host_v1::Command::kImportBookmarks>();
    import.destination = TopOfTheDefaultSpace();
    for (int i = 0; i < kKillRows; ++i) {
      AddImportedMark(import, BulkUrl(run, i), "Bulk");
    }
    const Clock::time_point imported = Clock::now();
    ASSERT_TRUE(Imported(core_.api().Execute(std::move(command))));
    ReportOnce(label + " ImportBookmarks of the chunk",
               MillisecondsSince(imported), "ms");
    MeasureWrites(
        core_.api(), label + " CreateBookmark at the end", [&](int i) {
          return !marks
                      ->CreateBookmark("Default", "default-space", "",
                                       MarkerUrl(run, i + 1), "Marker", nullptr)
                      .empty();
        });
    ASSERT_FALSE(HasFatalFailure());
    // Read after the writes: the source re-read the family by then.
    std::printf(
        "[ MEASURE  ] %s: the top level held %zu rows before the measured "
        "writes\n",
        label.c_str(), TopLevel(marks).size() - kRepeats);
    source.reset();
    core_.Settle();
  }
}

// Pins have the same rank scheme (DC crates/phi-core/src/pins.rs
// placements): kPinsTotal pins made one by one through the client in the
// default Space, the time of each kPinsBucket-th CreatePin's bucket.
constexpr int kPinsTotal = 2000;
constexpr int kPinsBucket = 250;

TEST_F(DataCoreScaleTest, DISABLED_PinsOneByOne) {
  std::unique_ptr<SpaceSource> source = core_.Open(root_.string());
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  PinStore* pins = source->Pins();
  std::vector<double> bucket;
  for (int i = 0; i < kPinsTotal; ++i) {
    const Clock::time_point start = Clock::now();
    ASSERT_FALSE(pins->CreatePin("Default", "default-space",
                                 "http://127.0.0.1:8123/pin/" + Padded(i, 5),
                                 "Pin")
                     .empty())
        << "CreatePin refused at " << i;
    bucket.push_back(MillisecondsSince(start));
    if (bucket.size() == kPinsBucket) {
      Report("pins " + std::to_string(i + 1 - kPinsBucket) + " to " +
                 std::to_string(i) + " CreatePin",
             bucket);
      bucket.clear();
    }
  }
  ASSERT_EQ(static_cast<size_t>(kPinsTotal),
            pins->Pins("Default", "default-space").size());
}

}  // namespace
}  // namespace phi_client
