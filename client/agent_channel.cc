// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_channel.h"

#include <asm-generic/socket.h>
#include <chrome/browser/phinomenon/phi_framework/phi_framework_api.h>
#include <errno.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/access_controller.h"
#include "client/agent_access_host.h"
#include "client/agent_http.h"
#include "client/agent_json.h"
#include "client/agent_peer_identity.h"
#include "client/agent_socket_files.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/agent_ws.h"
#include "client/ui_channel.h"

namespace phi_client {

namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kReadChunk = size_t{64} * 1024;
// The channel's own captures one connection waits for at most.
// One of the agent's that hangs for the whole of capture_repeat_limit_ms
// brings about 15 of them.
constexpr size_t kMaxUnanswered = 1024;
// The agent's unanswered captures one connection keeps track of.
constexpr size_t kMaxAgentCaptures = 64;
// The discovery document's bound (Windows StringSink kMaxDiscoveryDoc).
constexpr size_t kMaxDiscoveryDoc = 16u << 20;

constexpr char kTokenRefused[] = "Missing or invalid X-Phi-Token.\n";
// Windows phi_control_server.cc:990-995, with the switch's name as Mac
// writes it (DeveloperSettingsView.swift:139).
constexpr char kSwitchOff[] =
    "Phi refused this connection: agent control is off. Turn on "
    "\"Allow agents to control Phi (CDP)\" in Settings > Developer.\n";

bool KernelRandom(uint8_t* data, size_t size) {
  size_t done = 0;
  while (done < size) {
    const ssize_t got = getrandom(data + done, size - done, 0);
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got <= 0) {
      return false;
    }
    done += static_cast<size_t>(got);
  }
  return true;
}

// 32 random bytes as 64 lower-case hex digits (Windows RandomHex, :203-217).
std::optional<std::string> RandomHex(
    const std::function<bool(uint8_t*, size_t)>& random) {
  std::array<uint8_t, 32> raw = {};
  if (!random(raw.data(), raw.size())) {
    return std::nullopt;
  }
  return base::HexEncodeLower(raw);
}

// The executable of `pid` (/proc/<pid>/exe); "" when it cannot be read (the
// process is gone, or is not ours). Shown to the user, never trusted: any
// program can be renamed, and a script shows its interpreter (Windows
// phi_control_dispatcher.cc:338-346).
std::string ProgramOf(pid_t pid) {
  if (pid <= 0) {
    return "";
  }
  const std::string link = "/proc/" + base::NumberToString(pid) + "/exe";
  std::array<char, 4096> path = {};
  const ssize_t got = readlink(link.c_str(), path.data(), path.size());
  if (got <= 0 || static_cast<size_t>(got) >= path.size()) {
    return "";
  }
  return std::string(path.data(), static_cast<size_t>(got));
}

void Wake(int fd) {
  const uint64_t one = 1;
  // Non-blocking; a saturated counter is already a wake.
  (void)!write(fd, &one, sizeof(one));
}

// The framework's discovery document lands in a client-owned string (api
// rule 6). The sink counts what it was handed, so a producer that reports
// success without appending is caught (Windows StringSink, :611-645).
class StringSink final : public phi_framework::PhiStringSink {
 public:
  explicit StringSink(std::string* out) : out_(out) {}
  void Append(const char* data, size_t length) override {
    ++calls_;
    if (!data || length > kMaxDiscoveryDoc - out_->size()) {
      overflow_ = true;
      return;
    }
    out_->append(data, length);
  }
  bool Delivered() const { return calls_ > 0 && !overflow_; }

 private:
  std::string* out_;
  size_t calls_ = 0;
  bool overflow_ = false;
};

class FrameworkDevTools final : public AgentDevTools {
 public:
  explicit FrameworkDevTools(phi_framework::PhiFramework* framework)
      : framework_(framework) {}
  uint64_t OpenSession(const char* target_id,
                       phi_framework::PhiDevToolsClient* client) override {
    return framework_->OpenDevToolsSession(target_id, client);
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    framework_->SendDevToolsMessage(session, json, length);
  }
  void CloseSession(uint64_t session) override {
    framework_->CloseDevToolsSession(session);
  }
  bool DiscoveryJson(const char* path, std::string* out) override {
    StringSink sink(out);
    return framework_->DevToolsDiscoveryJson(path, &sink) && sink.Delivered();
  }
  void SetSessionScope(uint64_t session,
                       const int64_t* windows,
                       int count) override {
    framework_->SetDevToolsSessionScope(session, windows, count);
  }

 private:
  phi_framework::PhiFramework* framework_;
};

// The PhiDevToolsClient of one CDP session. The callbacks run on the UI
// thread and must return at once: they copy the message into the queue and
// wake the I/O thread, which owns the socket. Past `cap` queued bytes the
// queue only records the overflow, and the I/O thread drops the peer.
class Pump final : public phi_framework::PhiDevToolsClient {
 public:
  Pump(int wake_fd, size_t cap) : wake_fd_(wake_fd), cap_(cap) {}

  void OnDevToolsMessage(uint64_t session_id,
                         const char* json,
                         size_t length) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_ || overflow_) {
        return;
      }
      if (bytes_ + length > cap_) {
        overflow_ = true;
      } else {
        queue_.emplace_back(json, length);
        bytes_ += length;
      }
    }
    Wake(wake_fd_);
  }

  void OnDevToolsSessionClosed(uint64_t session_id) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      closed_ = true;
    }
    Wake(wake_fd_);
  }

  // Everything queued so far; `closed` and `overflow` are sticky.
  void Take(std::deque<std::string>* out, bool* closed, bool* overflow) {
    std::lock_guard<std::mutex> lock(mutex_);
    out->swap(queue_);
    queue_.clear();
    bytes_ = 0;
    *closed = closed_;
    *overflow = overflow_;
  }

 private:
  const int wake_fd_;
  const size_t cap_;
  std::mutex mutex_;
  std::deque<std::string> queue_;
  size_t bytes_ = 0;
  bool closed_ = false;
  bool overflow_ = false;
};

// Wakes the UI thread from the I/O thread while nothing polls it (with the
// switch off the UiChannel is not retained). The framework reports a session on
// a target that does not exist as closed, ON THE UI THREAD
// (phi_framework_api.h:1978-2005; phi_devtools_transport.cc Attach), and a task
// posted to the UiChannel from the UI thread runs at once, with whatever the
// I/O thread queued before it (ui_channel.h).
class UiWaker final : public phi_framework::PhiDevToolsClient {
 public:
  explicit UiWaker(std::shared_ptr<UiChannel> ui) : ui_(std::move(ui)) {}
  void OnDevToolsMessage(uint64_t, const char*, size_t) override {}
  void OnDevToolsSessionClosed(uint64_t) override {
    if (ui_) {
      ui_->Post([] {});
    }
  }

 private:
  const std::shared_ptr<UiChannel> ui_;
};

// No DevTools target has this id (theirs are hex GUIDs).
constexpr char kNoSuchTarget[] = "phi-agent-wake";

enum class Phase {
  kHead,      // Reading the request head.
  kWaiting,   // A request read, its answer waiting for the UI thread or
              // for the agent walk.
  kDevTools,  // A CDP session.
  kControl,   // The /phi-agent channel.
  kClosing,   // Writing what is left, then closing.
};

// What a connection waits for from the UI thread: the answer
// of a task verb, or which targets its capability may see before a
// /json/list is answered or a page's session is opened; or the
// user's answer to "Agent access request" before it is let in at all; or
// the agent walk of a /phi-agent upgrade before its 101.
struct Waiting {
  enum class Kind { kVerb, kList, kTarget, kConsent, kResolve };
  Kind kind = Kind::kVerb;
  // Which wait this is: a reply for an earlier wait of the connection (one
  // that timed out) is not this one's.
  uint64_t ticket = 0;
  // None: it waits as long as it takes (kResolve: Mac's walk has no
  // timeout either).
  std::optional<Clock::time_point> deadline;
  // kVerb: the request's id on the control wire.
  std::optional<int> request_id;
  // kList: the discovery document to cut down.
  std::string document;
  // kTarget: the page and the 101 to send once it may be opened.
  std::string target;
  std::string handshake;
  // kConsent: the request to route once the user allowed it; kResolve: the
  // upgrade the 101 answers.
  HttpRequestHead head;
};

// The UI thread's answer for a waiting connection.
struct Completion {
  uint64_t connection = 0;
  uint64_t ticket = 0;
  AgentVerbResult result;
  std::vector<bool> visible;
  // kConsent: what the user said; anything but kAllowed is a refusal.
  AgentAccessAnswer access = AgentAccessAnswer::kRefused;
  // kResolve: the agent the walk found.
  std::optional<pid_t> agent_pid;
  // No answer but an event for the control connections of the
  // capability `owner` (connection 0), queued with the answers so that it
  // goes out in the order the UI thread sent them.
  bool event = false;
  std::string owner;
  std::string type;
  std::string payload;
};

// A completion that carries a verb's answer.
Completion Answering(AgentVerbResult result) {
  Completion completion;
  completion.result = std::move(result);
  return completion;
}

// The next capture of the channel's own for one
// sessionId.
struct FollowUp {
  Clock::time_point due;
  // Not the one that follows the agent's capture but a further one: sent
  // only while a capture of the agent's is unanswered.
  bool repeat = false;
};

// A capture of the agent's the framework has not answered.
struct AgentCapture {
  std::string session_id;
  int id = 0;
  // From here on nothing more is sent for it.
  Clock::time_point give_up;
};

struct Connection {
  Connection(uint64_t number,
             int socket,
             Clock::time_point deadline,
             size_t max_message)
      : id(number), fd(socket), head_deadline(deadline), decoder(max_message) {}

  const uint64_t id;
  int fd;
  // The connecting process (SO_PEERCRED): shown to the user and the start
  // of the agent walk the control 101 echoes; never trusted.
  pid_t pid = 0;
  Phase phase = Phase::kHead;
  Clock::time_point head_deadline;
  std::string in;
  std::string out;
  WsDecoder decoder;
  int protocol = 1;
  uint64_t session = 0;
  std::unique_ptr<Pump> pump;
  std::optional<Waiting> waiting;
  // The peer half-closed: nothing more comes, an answer still goes out.
  bool peer_done = false;
  bool dead = false;
  // The count of the switch's turn-offs when this connection was accepted
  // (Core::cut_epoch): a later count means the switch has gone off since, and
  // a connection that passed the gate before then is cut.
  uint64_t epoch = 0;
  // A CDP session on the browser target (not a page's).
  bool browser_target = false;
  // The channel's own captures still to send, by the sessionId
  // they go to ("" for the session's own target), each with its due time;
  // and the id the next one takes (counting down through the reserved ids).
  std::map<std::string, FollowUp> follow_ups;
  // While one of a sessionId's is here, further follow-ups go
  // to that sessionId.
  std::vector<AgentCapture> captures;
  int next_follow_up = kAgentReservedIdMax;
  // The channel's captures sent and not yet answered, by id, with the
  // sessionId each went to: only their answers are kept from the peer.
  // Bounded: a capture never answered (a closed child session answers at
  // once) must not grow it.
  std::map<int, std::string> unanswered;
};

// The agent walks of /phi-agent upgrades, one at a time in the
// order they came, on a thread of their own (Mac's serial authQueue,
// AgentCDPListener.swift:349-359): a walk stuck on a file system that does
// not answer holds up the later upgrades, never a connection that is open.
// Shared with that thread, which outlives the channel when a walk is stuck.
class Resolver {
 public:
  struct Job {
    uint64_t connection = 0;
    uint64_t ticket = 0;
    pid_t peer = 0;
  };
  using Deliver = std::function<void(const Job& job, std::optional<pid_t>)>;

  explicit Resolver(std::shared_ptr<const ProcessTable> table)
      : table_(std::move(table)) {}

  // The thread's body; `deliver` runs on it with each result.
  void Run(const Deliver& deliver) {
    for (;;) {
      Job job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
        if (stopping_) {
          return;
        }
        job = jobs_.front();
        jobs_.pop_front();
        busy_ = true;
      }
      const std::optional<pid_t> agent = ResolveAgentPid(job.peer, *table_);
      // Delivered under the lock: once Stop has returned nothing more is
      // delivered, so this thread never holds the last reference to the
      // channel's core.
      std::lock_guard<std::mutex> lock(mutex_);
      busy_ = false;
      if (stopping_) {
        return;
      }
      deliver(job, agent);
    }
  }
  void Add(const Job& job) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      jobs_.push_back(job);
    }
    cv_.notify_all();  // One waiter: the thread.
  }
  // Drops the queued walk of a connection that is gone.
  void Cancel(uint64_t connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(jobs_, [connection](const Job& job) {
      return job.connection == connection;
    });
  }
  // Ends the thread and drops what is queued; true when no walk is under
  // way, so the thread ends at once and may be joined.
  bool Stop() {
    bool idle = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      jobs_.clear();
      idle = !busy_;
    }
    cv_.notify_all();  // One waiter: the thread.
    return idle;
  }

 private:
  const std::shared_ptr<const ProcessTable> table_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Job> jobs_;
  bool busy_ = false;
  bool stopping_ = false;
};

}  // namespace

std::unique_ptr<AgentDevTools> FrameworkAgentDevTools(
    phi_framework::PhiFramework* framework) {
  return std::make_unique<FrameworkDevTools>(framework);
}

bool AgentControlSwitchOn(const GlobalPreferences& preferences) {
  return preferences.Setting(kDeveloperModeEnabled) &&
         preferences.Setting(kCDPAgentAccessEnabled);
}

// What the I/O thread runs on. Shared with the channel object so that a
// thread Stop had to leave behind still finds it.
struct AgentChannel::Core : std::enable_shared_from_this<AgentChannel::Core> {
  Core(AgentChannelOptions o,
       std::shared_ptr<AgentDevTools> d,
       int listen,
       int wake,
       std::string t,
       std::string c)
      : options(std::move(o)),
        devtools(std::move(d)),
        listen_fd(listen),
        wake_fd(wake),
        token(std::move(t)),
        capability(std::move(c)) {}
  ~Core() { close(wake_fd); }

  void Run();
  void Accept();
  void ReadFrom(Connection& c);
  void Admit(Connection& c, const HttpRequestHead& head);
  // What an admitted request reaches (the switch is on, or the user allowed
  // it).
  void Route(Connection& c, const HttpRequestHead& head);
  // Holds `c` while the UI thread asks the user.
  void AskAccess(Connection& c, const HttpRequestHead& head);
  // Tells the UI thread that `c` no longer waits for the user. I/O thread.
  void Withdraw(const Connection& c);
  void WakeUi();
  void ServeDiscovery(Connection& c, const std::string& path, bool list);
  void ServeFrames(Connection& c);
  void Drain(Connection& c);
  // The clock of the captures' timers (AgentChannelOptions::now).
  Clock::time_point CaptureNow() const;
  void SendFollowUps(Connection& c);
  void Flush(Connection& c);
  void Respond(Connection& c, const std::string& response);
  // The switch's refusal, one answer for every reason (Windows
  // phi_control_server.cc:989-995).
  void RefuseOff(Connection& c);
  void Teardown(Connection& c);

  // The UI thread's half. Any thread.
  void Publish(const AgentTaskSnapshot& snapshot);
  void Complete(Completion completion);
  // I/O thread.
  void TakeUpdates();
  void PushEvent(const Completion& event);
  void ExpireWaits(Clock::time_point now);
  void Resume(Connection& c, Completion completion);
  void ApplyScope(Connection& c);
  std::vector<int64_t> OwnWindows() const;
  AgentPrincipal Principal(const Connection& c) const;
  void AnswerControl(Connection& c, const std::string& message);
  // Posts `work` to the UI thread for `c`, which then waits as `waiting`
  // says (moved from) for at most `timeout_ms`; false, with `waiting` left
  // as it was and nothing waiting, when it cannot be posted.
  bool Defer(
      Connection& c,
      Waiting& waiting,
      int timeout_ms,
      std::function<void(AgentTaskHost* host,
                         const std::function<void(Completion)>& done)> work);
  void AskVisible(Connection& c,
                  Waiting waiting,
                  std::vector<AgentTargetRef> targets);
  // Holds the /phi-agent upgrade `head` of `c` while the
  // resolver walks for its agent.
  void ResolveAgent(Connection& c, const HttpRequestHead& head);

  const AgentChannelOptions options;
  const std::shared_ptr<AgentDevTools> devtools;
  const int listen_fd;
  const int wake_fd;
  const std::string token;
  const std::string capability;
  // Where the agent walks run; set before the I/O thread starts.
  std::shared_ptr<Resolver> resolver;
  std::atomic<bool> switch_on{false};
  // Counts the times the switch went from on to off (Mac
  // AppController+Settings.swift:54-90, Windows SeverAgentConnections,
  // phi_control_server.cc:1455-). Counted, not sampled: a switch turned off
  // and on again before the I/O thread looks has still cut.
  std::atomic<uint64_t> cut_epoch{0};
  // The user denied a connection this run (Windows
  // agent_control_denied_, phi_control_dispatcher.cc:394-398, :439-441):
  // every later one with the switch off is refused without a question. Set
  // on the UI thread with the answer, cleared there when the switch changes
  // (Windows ForgetAgentControlDenial, phi_coordinator.cc:4880-4889); read
  // on the I/O thread too.
  std::atomic<bool> denied{false};
  std::atomic<bool> stopping{false};
  std::vector<std::unique_ptr<Connection>> connections;
  uint64_t next_connection = 1;
  uint64_t next_ticket = 1;

  // Set before the I/O thread starts; Post is legal on any thread.
  std::shared_ptr<UiChannel> ui;
  // The I/O thread's: the wake and the session it opened last (closed
  // before the next is opened, and at the end).
  std::unique_ptr<UiWaker> waker;
  uint64_t wake_session = 0;
  // Read on the UI thread only (in the tasks posted there).
  AgentTaskHost* host = nullptr;
  // Read on the UI thread, and by the I/O thread to know whether anyone can
  // ask at all; set before the I/O thread starts.
  AgentAccessHost* access_host = nullptr;

  // What the UI thread hands over, under `updates_mutex`.
  std::mutex updates_mutex;
  std::deque<Completion> completions;
  AgentTaskSnapshot published;
  uint64_t generation = 0;
  // The I/O thread's copy of the last snapshot it applied.
  AgentTaskSnapshot applied;
  uint64_t applied_generation = 0;

  std::mutex done_mutex;
  std::condition_variable done_cv;
  bool done = false;
};

void AgentChannel::Core::Run() {
  std::vector<pollfd> fds;
  while (!stopping.load()) {
    fds.clear();
    fds.push_back({listen_fd, POLLIN, 0});
    fds.push_back({wake_fd, POLLIN, 0});
    int timeout_ms = -1;
    const Clock::time_point now = Clock::now();
    // Shortens the wait to reach `deadline` (a millisecond late, never
    // early).
    const auto until = [&timeout_ms, now](Clock::time_point deadline) {
      const auto left =
          std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
              .count();
      const int wait = static_cast<int>(std::max<int64_t>(0, left)) + 1;
      timeout_ms = timeout_ms < 0 ? wait : std::min(timeout_ms, wait);
    };
    for (const auto& c : connections) {
      short events = c->phase == Phase::kClosing || c->peer_done ? 0 : POLLIN;
      if (!c->out.empty()) {
        events |= POLLOUT;
      }
      fds.push_back({c->fd, events, 0});
      if (const std::optional<Waiting>& waiting = c->waiting;
          waiting && waiting->deadline) {
        until(*waiting->deadline);
      }
      if (c->phase == Phase::kHead) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                              c->head_deadline - now)
                              .count();
        const int wait = static_cast<int>(std::max<int64_t>(0, left)) + 1;
        timeout_ms = timeout_ms < 0 ? wait : std::min(timeout_ms, wait);
      }
      for (const auto& [session_id, follow_up] : c->follow_ups) {
        // On the captures' clock, which is `now`'s but for a test's.
        until(now + (follow_up.due - CaptureNow()));
      }
    }
    if (poll(fds.data(), fds.size(), timeout_ms) < 0 && errno != EINTR) {
      std::fprintf(stderr, "[PhiAgent] poll failed; the channel stops\n");
      break;
    }
    if (stopping.load()) {
      break;
    }
    if (fds[1].revents & POLLIN) {
      uint64_t count = 0;
      (void)!read(wake_fd, &count, sizeof(count));
    }
    // The switch went off since a connection was let in: cut it, whatever it
    // is doing (the channel's own sessions are closed with it, by Teardown).
    // A connection still reading its head, or answering a refusal, was not
    // let in and is left alone; one waiting for the UI thread was.
    const uint64_t epoch_now = cut_epoch.load();
    for (const auto& c : connections) {
      if ((c->phase == Phase::kDevTools || c->phase == Phase::kControl ||
           c->phase == Phase::kWaiting) &&
          c->epoch != epoch_now) {
        c->dead = true;
      }
    }
    // What the UI thread handed over, before anything is read: a scope it
    // published is in place for whatever this turn opens.
    TakeUpdates();
    // The connections polled are the first fds.size() - 2; Accept adds new
    // ones after them.
    const size_t polled = fds.size() - 2;
    for (size_t i = 0; i < polled; ++i) {
      Connection& c = *connections[i];
      const short revents = fds[i + 2].revents;
      if (c.dead) {
        continue;  // Cut above: nothing more is read from it.
      }
      if (revents & (POLLIN | POLLHUP | POLLERR)) {
        ReadFrom(c);
      }
    }
    if (fds[0].revents & POLLIN) {
      Accept();
    }
    const Clock::time_point after = Clock::now();
    ExpireWaits(after);
    for (const auto& c : connections) {
      if (c->phase == Phase::kHead && after >= c->head_deadline) {
        c->dead = true;  // Too slow: the slot is freed, nothing is said.
      }
      if (!c->dead) {
        Drain(*c);
      }
      if (!c->dead) {
        SendFollowUps(*c);
      }
      if (!c->dead) {
        Flush(*c);
      }
    }
    for (auto it = connections.begin(); it != connections.end();) {
      if ((*it)->dead) {
        if (const std::optional<Waiting>& waiting = (*it)->waiting;
            waiting && waiting->kind == Waiting::Kind::kResolve) {
          resolver->Cancel((*it)->id);
        }
        Withdraw(**it);
        Teardown(**it);
        it = connections.erase(it);
      } else {
        ++it;
      }
    }
  }
  // Every session closes (and returns) before its pump is destroyed.
  for (const auto& c : connections) {
    Teardown(*c);
  }
  connections.clear();
  if (wake_session != 0) {
    devtools->CloseSession(wake_session);
    wake_session = 0;
  }
  close(listen_fd);
  std::lock_guard<std::mutex> lock(done_mutex);
  done = true;
  done_cv.notify_all();
}

void AgentChannel::Core::Accept() {
  for (;;) {
    const int fd =
        accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) {
      return;  // Drained (EAGAIN) or a transient error.
    }
    // Gate 1, the cap: counted with the new one (Windows :972-974).
    if (static_cast<int>(connections.size()) + 1 > options.max_connections) {
      const std::string response = HttpText(
          "429 Too Many Requests", "Too many concurrent connections to Phi.\n");
      (void)!send(fd, response.data(), response.size(),
                  MSG_NOSIGNAL | MSG_DONTWAIT);
      close(fd);
      continue;
    }
    // Gate 2, the peer's uid: another user is closed without an answer
    // (Mac getpeereid, AgentCDPListener.swift:362-366).
    ucred peer = {};
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 ||
        peer.uid != options.peer_uid) {
      close(fd);
      continue;
    }
    connections.push_back(std::make_unique<Connection>(
        next_connection++, fd,
        Clock::now() + std::chrono::milliseconds(options.head_timeout_ms),
        options.max_message_bytes));
    connections.back()->pid = peer.pid;
  }
}

void AgentChannel::Core::ReadFrom(Connection& c) {
  std::array<char, kReadChunk> chunk;
  // A peer may half-close once its request is sent: what it sent is still
  // read and answered, and the connection ends once the answer is out.
  bool peer_done = false;
  for (;;) {
    const ssize_t got = recv(c.fd, chunk.data(), chunk.size(), MSG_DONTWAIT);
    if (got > 0) {
      if (c.phase != Phase::kClosing) {
        c.in.append(chunk.data(), static_cast<size_t>(got));
      }
      if (c.in.size() > options.max_head_bytes + options.max_message_bytes) {
        c.dead = true;  // More than any one step can use.
        return;
      }
      continue;
    }
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got == 0) {
      peer_done = true;
      break;
    }
    if (errno != EAGAIN && errno != EWOULDBLOCK) {
      c.dead = true;  // The socket failed.
      return;
    }
    break;
  }
  if (c.phase == Phase::kHead) {
    HttpRequestHead head;
    size_t consumed = 0;
    switch (ParseRequestHead(c.in, options.max_head_bytes, &head, &consumed)) {
      case HeadParse::kNeedMore:
        c.dead = peer_done;  // A head that can no longer end.
        return;
      case HeadParse::kTooLarge:
      case HeadParse::kMalformed:
        c.dead = true;  // Nothing to answer (Windows :975-976).
        return;
      case HeadParse::kComplete:
        c.in.erase(0, consumed);
        Admit(c, head);
        break;
    }
  }
  if (c.phase == Phase::kDevTools || c.phase == Phase::kControl) {
    ServeFrames(c);
  }
  if (peer_done) {
    c.peer_done = true;
    // Nothing more will come and nothing is left to answer; or the
    // connection is held for the user's answer and taken as gone, so the
    // question does not wait for it; or for its agent walk,
    // whose 101 nobody would use.
    const bool held =
        c.waiting && (c.waiting->kind == Waiting::Kind::kConsent ||
                      c.waiting->kind == Waiting::Kind::kResolve);
    if (held || (c.phase != Phase::kClosing && c.phase != Phase::kWaiting)) {
      c.dead = true;
    }
  }
}

void AgentChannel::Core::Respond(Connection& c, const std::string& response) {
  c.out += response;
  c.phase = Phase::kClosing;
}

void AgentChannel::Core::RefuseOff(Connection& c) {
  Respond(c, HttpText("403 Forbidden", kSwitchOff));
}

void AgentChannel::Core::Admit(Connection& c, const HttpRequestHead& head) {
  // The count is read BEFORE the switch: a turn-off between the two reads
  // leaves this connection with an old count, so it is cut at once.
  c.epoch = cut_epoch.load();
  // Gate 3, the token. No UI, no log line: a process that cannot read the
  // data directory must learn nothing here (Windows :977-981).
  const std::optional<std::string> presented = head.Header("x-phi-token");
  if (!presented || !TokenMatches(token, *presented)) {
    Respond(c, HttpText("403 Forbidden", kTokenRefused));
    return;
  }
  // Gate 4, the master switch. A presented capability never stands in for
  // it (Windows phi_control_dispatcher.cc:356-366): it is not read at all.
  // Off, the user is asked whether to turn it on.
  if (!switch_on.load()) {
    AskAccess(c, head);
    return;
  }
  Route(c, head);
}

void AgentChannel::Core::AskAccess(Connection& c, const HttpRequestHead& head) {
  // Denied earlier in this run: no second question (Windows
  // phi_control_dispatcher.cc:394-398).
  if (denied.load() || !access_host) {
    RefuseOff(c);
    return;
  }
  Waiting waiting;
  waiting.kind = Waiting::Kind::kConsent;
  waiting.head = head;
  AgentAccessRequest request;
  request.pid = c.pid;
  request.program = ProgramOf(c.pid);
  // The id is the wait's ticket, which Defer takes next.
  request.id = next_ticket;
  const bool posted =
      Defer(c, waiting, options.consent_timeout_ms,
            [self = shared_from_this(), request](
                AgentTaskHost*, const std::function<void(Completion)>& done) {
              // On the UI thread. What changed while this was on its way
              // decides first: the switch turned on, or a denial came.
              Completion completion;
              if (self->switch_on.load()) {
                completion.access = AgentAccessAnswer::kAllowed;
                done(std::move(completion));
                return;
              }
              if (self->denied.load() || !self->access_host) {
                done(std::move(completion));
                return;
              }
              // While the question is open the UI thread polls, so a withdrawal
              // or a later connection reaches it in time; the reply lets go.
              self->ui->Retain();
              self->access_host->AskAgentAccess(
                  request, [self, done](AgentAccessAnswer answer) {
                    self->ui->Release();
                    if (answer == AgentAccessAnswer::kDenied) {
                      self->denied.store(true);
                    }
                    Completion completion;
                    completion.access = answer;
                    done(std::move(completion));
                  });
            });
  if (!posted) {
    RefuseOff(c);
    return;
  }
  WakeUi();
}

void AgentChannel::Core::WakeUi() {
  if (wake_session != 0) {
    devtools->CloseSession(wake_session);  // Returns once its callback has.
  }
  if (!waker) {
    waker = std::make_unique<UiWaker>(ui);
  }
  wake_session = devtools->OpenSession(kNoSuchTarget, waker.get());
}

void AgentChannel::Core::Withdraw(const Connection& c) {
  if (!c.waiting || c.waiting->kind != Waiting::Kind::kConsent || !ui) {
    return;
  }
  const uint64_t id = c.waiting->ticket;
  // Posted while the question is open, which keeps the UI thread polling.
  ui->Post([self = shared_from_this(), id] {
    if (self->access_host) {
      self->access_host->WithdrawAgentAccess(id);
    }
  });
}

void AgentChannel::Core::Route(Connection& c, const HttpRequestHead& head) {
  std::string handshake;
  switch (ChooseRoute(head)) {
    case AgentRoute::kJsonVersion:
      ServeDiscovery(c, "/json/version", false);
      return;
    case AgentRoute::kJsonList:
      ServeDiscovery(c, NormalizePath(head.target), true);
      return;
    case AgentRoute::kBrowserSession: {
      if (!BuildWebSocketHandshake(head, capability, 1, std::nullopt,
                                   &handshake)) {
        Respond(c, handshake);
        return;
      }
      // THE browser target, whatever id the path carried; its scope stays
      // the framework's default, the empty set (phi_framework_api.h:
      // 1687-1706).
      auto pump = std::make_unique<Pump>(wake_fd, options.max_queued_bytes);
      const uint64_t session = devtools->OpenSession("", pump.get());
      if (session == 0) {
        Respond(c, HttpText("503 Service Unavailable",
                            "DevTools is shutting down.\n"));
        return;
      }
      c.session = session;
      c.pump = std::move(pump);
      c.browser_target = true;
      // Scoped before the 101: the peer's first message must already find
      // its tasks' Browsers (Windows phi_control_server.cc:1314-1318).
      ApplyScope(c);
      c.out += handshake;
      c.phase = Phase::kDevTools;
      return;
    }
    case AgentRoute::kTargetSession: {
      if (!BuildWebSocketHandshake(head, capability, 1, std::nullopt,
                                   &handshake)) {
        Respond(c, handshake);
        return;
      }
      // Only a target the capability may see is ever opened (Windows
      // :1294-1300); the UI thread knows which. With no task
      // Browser there is nothing to ask.
      const std::string target = TargetIdOf(head);
      if (target.empty() || OwnWindows().empty()) {
        Respond(c, HttpText("404 Not Found", "No such target.\n"));
        return;
      }
      Waiting waiting;
      waiting.kind = Waiting::Kind::kTarget;
      waiting.target = target;
      waiting.handshake = handshake;
      AskVisible(c, std::move(waiting), {AgentTargetRef{target, ""}});
      return;
    }
    case AgentRoute::kControl:
      c.protocol = RequestedProtocol(head);
      // A bad upgrade is answered at once; a good one waits for its agent.
      if (!BuildWebSocketHandshake(head, capability, c.protocol, std::nullopt,
                                   &handshake)) {
        Respond(c, handshake);
        return;
      }
      ResolveAgent(c, head);
      return;
    case AgentRoute::kNoSuchWebSocket:
      Respond(c, HttpText("404 Not Found", "No such WebSocket path.\n"));
      return;
    case AgentRoute::kNotFound:
      Respond(c, HttpText("404 Not Found", "No such path.\n"));
      return;
  }
}

void AgentChannel::Core::ServeDiscovery(Connection& c,
                                        const std::string& path,
                                        bool list) {
  // Blocks this thread for the framework's bounded UI hop (5 s at most,
  // phi_devtools_transport.cc:70).
  std::string document;
  std::optional<std::string> body;
  if (devtools->DiscoveryJson(path.c_str(), &document)) {
    if (list) {
      // The targets it names, collected by a pass that keeps none: nullopt
      // when the document is no list.
      std::vector<AgentTargetRef> targets;
      body = FilterTargetList(
          document, [&targets](const std::string& id, const std::string& type) {
            targets.push_back({id, type});
            return false;
          });
      if (body && !targets.empty() && !OwnWindows().empty()) {
        // Which of them the capability may see is the UI thread's to say.
        Waiting waiting;
        waiting.kind = Waiting::Kind::kList;
        waiting.document = std::move(document);
        AskVisible(c, std::move(waiting), std::move(targets));
        return;
      }
    } else if (IsJsonObject(document)) {
      body = std::move(document);
    }
  }
  if (body) {
    Respond(c,
            HttpResponse("200 OK", "application/json; charset=UTF-8", *body));
  } else {
    Respond(c, HttpText("503 Service Unavailable",
                        "DevTools discovery unavailable.\n"));
  }
}

void AgentChannel::Core::ServeFrames(Connection& c) {
  for (;;) {
    if (c.waiting) {
      return;  // In order: the rest waits for the answer the UI thread owes.
    }
    int opcode = 0;
    std::string message;
    const WsDecoder::Result result = c.decoder.Next(&c.in, &opcode, &message);
    if (result == WsDecoder::kNeedMore) {
      return;
    }
    if (result == WsDecoder::kProtocolError) {
      Respond(c, WsCloseFrame(1002));
      return;
    }
    if (opcode == kWsClose) {
      // Echoed, so the peer's close handshake completes.
      Respond(c, WsFrame(kWsClose, message.substr(0, 2)));
      return;
    }
    if (opcode == kWsPing) {
      c.out += WsFrame(kWsPong, message);
      continue;
    }
    if (opcode != kWsText) {
      continue;  // Pong, binary: nothing to do.
    }
    if (c.phase == Phase::kControl) {
      AnswerControl(c, message);
      continue;
    }
    // Every message is judged before the framework sees it: only
    // Target.createTarget, which would open a tab in the user's window, is
    // answered here; the rest is the framework's scope's to judge
    // (Windows refuses only createTarget, :1434-1452).
    const AgentCdpVerdict verdict = JudgeBrowserSessionMessage(message);
    if (verdict.action == AgentCdpVerdict::Action::kAnswer) {
      c.out += WsFrame(kWsText, verdict.answer);
      continue;
    }
    devtools->SendMessage(c.session, message.data(), message.size());
    // The browser target itself has no page to capture: Chromium answers
    // that at once.
    if (verdict.capture && (!c.browser_target || !verdict.session_id.empty())) {
      const Clock::time_point now = CaptureNow();
      // Captures close together share one: each moves the due time.
      c.follow_ups[verdict.session_id] = {
          now + std::chrono::milliseconds(options.capture_follow_up_ms)};
      if (verdict.id) {
        c.captures.push_back(
            {verdict.session_id, *verdict.id,
             now + std::chrono::milliseconds(options.capture_repeat_limit_ms)});
        if (c.captures.size() > kMaxAgentCaptures) {
          c.captures.erase(c.captures.begin());  // The oldest.
        }
      }
    }
  }
}

void AgentChannel::Core::AnswerControl(Connection& c,
                                       const std::string& message) {
  std::string refusal;
  std::optional<AgentControlRequest> request =
      ReadControlMessage(message, c.protocol, &refusal);
  if (!request) {
    c.out += WsFrame(kWsText, refusal);
    return;
  }
  const AgentPrincipal principal = Principal(c);
  const AgentVerbSpec* spec =
      FindAgentVerb(request->type, request->payload_json);
  if (!spec || spec->handler || !MayCallAgentVerb(*spec, principal)) {
    c.out += WsFrame(
        kWsText,
        ControlReply(c.protocol, request->id,
                     DispatchAgentVerb(request->type, request->payload_json,
                                       principal)));
    return;
  }
  // A task verb: the UI thread answers it, now or once its work is done
  // (Windows Deferred); this connection's later messages wait for it.
  Waiting waiting;
  waiting.kind = Waiting::Kind::kVerb;
  waiting.request_id = request->id;
  const bool create = request->type == "agentSpace.create";
  const bool posted = Defer(
      c, waiting,
      create ? options.create_timeout_ms : options.ui_call_timeout_ms,
      [principal, type = request->type, payload = request->payload_json](
          AgentTaskHost* host, const std::function<void(Completion)>& done) {
        if (!host) {
          done(Answering(AgentVerbResult::Fail(AgentErrorCode::kInternal)));
          return;
        }
        host->RunAgentVerb(
            principal, type, payload,
            [done](const AgentVerbResult& result) { done(Answering(result)); });
      });
  if (!posted) {
    c.out +=
        WsFrame(kWsText,
                ControlReply(c.protocol, request->id,
                             AgentVerbResult::Fail(AgentErrorCode::kInternal)));
  }
}

bool AgentChannel::Core::Defer(
    Connection& c,
    Waiting& waiting,
    int timeout_ms,
    std::function<void(AgentTaskHost* host,
                       const std::function<void(Completion)>& done)> work) {
  if (!ui) {
    return false;
  }
  const uint64_t id = c.id;
  const uint64_t ticket = next_ticket++;
  std::shared_ptr<Core> self = shared_from_this();
  const bool posted = ui->Post([self, id, ticket, work = std::move(work)] {
    // On the UI thread.
    work(self->host, [self, id, ticket](Completion completion) {
      completion.connection = id;
      completion.ticket = ticket;
      self->Complete(std::move(completion));
    });
  });
  if (!posted) {
    return false;
  }
  waiting.ticket = ticket;
  waiting.deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
  c.waiting = std::move(waiting);
  if (c.phase == Phase::kHead) {
    c.phase = Phase::kWaiting;
  }
  return true;
}

void AgentChannel::Core::AskVisible(Connection& c,
                                    Waiting waiting,
                                    std::vector<AgentTargetRef> targets) {
  const bool posted = Defer(
      c, waiting, options.ui_call_timeout_ms,
      [owner = capability, targets = std::move(targets)](
          AgentTaskHost* host, const std::function<void(Completion)>& done) {
        Completion completion;
        if (host) {
          completion.visible = host->AgentTargetsVisible(owner, targets);
        }
        done(std::move(completion));
      });
  if (!posted) {
    // Nobody to ask: nothing is visible.
    c.waiting = std::move(waiting);
    Resume(c, Completion());
  }
}

void AgentChannel::Core::ResolveAgent(Connection& c,
                                      const HttpRequestHead& head) {
  Waiting waiting;
  waiting.kind = Waiting::Kind::kResolve;
  waiting.ticket = next_ticket++;
  waiting.head = head;
  resolver->Add({c.id, waiting.ticket, c.pid});
  c.waiting = std::move(waiting);
  c.phase = Phase::kWaiting;
}

void AgentChannel::Core::Publish(const AgentTaskSnapshot& snapshot) {
  {
    std::lock_guard<std::mutex> lock(updates_mutex);
    published = snapshot;
    ++generation;
  }
  Wake(wake_fd);
}

void AgentChannel::Core::Complete(Completion completion) {
  {
    std::lock_guard<std::mutex> lock(updates_mutex);
    completions.push_back(std::move(completion));
  }
  Wake(wake_fd);
}

void AgentChannel::Core::TakeUpdates() {
  std::deque<Completion> done;
  bool rescope = false;
  {
    // One lock for both: the UI thread publishes a task's scope before it
    // answers the verb that made it, so the scope is applied first.
    std::lock_guard<std::mutex> lock(updates_mutex);
    done.swap(completions);
    if (generation != applied_generation) {
      applied = published;
      applied_generation = generation;
      rescope = true;
    }
  }
  if (rescope) {
    for (const auto& c : connections) {
      if (c->session != 0 && !c->dead) {
        ApplyScope(*c);
      }
    }
  }
  for (Completion& completion : done) {
    if (completion.event) {
      PushEvent(completion);
      continue;
    }
    for (const auto& c : connections) {
      const std::optional<Waiting>& waiting = c->waiting;
      if (c->id == completion.connection && waiting &&
          waiting->ticket == completion.ticket && !c->dead) {
        Resume(*c, std::move(completion));
        break;
      }
    }
    // A connection that is gone, or answered already, drops it.
  }
}

void AgentChannel::Core::PushEvent(const Completion& event) {
  // Only the control channels of the event's owner (Mac
  // broadcastToTaskDriver, AgentSpaceManager.swift:1554-1559; Windows
  // EventAudience, phi_control_server.h:117-123); a CDP session gets none.
  for (const auto& c : connections) {
    if (c->phase == Phase::kControl && !c->dead &&
        Principal(*c).capability_id == event.owner) {
      c->out += WsFrame(
          kWsText, AgentEventMessage(c->protocol, event.type, event.payload));
    }
  }
}

void AgentChannel::Core::ExpireWaits(Clock::time_point now) {
  for (const auto& c : connections) {
    const std::optional<Waiting>& waiting = c->waiting;
    if (waiting && waiting->deadline && !c->dead && now >= *waiting->deadline) {
      // The UI thread did not answer in time: a verb times out, a target
      // stays invisible (Windows WaitUiCall's failure, :283-286,
      // :1246-1252), a connection held for the user is refused and the
      // question no longer waits for it (phi_control_dispatcher.cc:324-326;
      // nothing is remembered).
      Withdraw(*c);
      Resume(*c, Answering(AgentVerbResult::Fail(AgentErrorCode::kTimeout)));
    }
  }
}

void AgentChannel::Core::Resume(Connection& c, Completion completion) {
  if (!c.waiting) {
    return;
  }
  Waiting waiting = std::move(*c.waiting);
  c.waiting.reset();
  switch (waiting.kind) {
    case Waiting::Kind::kVerb:
      c.out += WsFrame(kWsText, ControlReply(c.protocol, waiting.request_id,
                                             completion.result));
      ServeFrames(c);  // What the peer sent meanwhile.
      return;
    case Waiting::Kind::kList: {
      size_t index = 0;
      const std::vector<bool>& visible = completion.visible;
      const std::optional<std::string> body = FilterTargetList(
          waiting.document,
          [&index, &visible](const std::string&, const std::string&) {
            const bool shown = index < visible.size() && visible[index];
            ++index;
            return shown;
          });
      Respond(c, body ? HttpResponse("200 OK",
                                     "application/json; charset=UTF-8", *body)
                      : HttpText("503 Service Unavailable",
                                 "DevTools discovery unavailable.\n"));
      return;
    }
    case Waiting::Kind::kTarget: {
      if (completion.visible.size() != 1 || !completion.visible[0]) {
        Respond(c, HttpText("404 Not Found", "No such target.\n"));
        return;
      }
      auto pump = std::make_unique<Pump>(wake_fd, options.max_queued_bytes);
      const uint64_t session =
          devtools->OpenSession(waiting.target.c_str(), pump.get());
      if (session == 0) {
        Respond(c, HttpText("503 Service Unavailable",
                            "DevTools is shutting down.\n"));
        return;
      }
      c.session = session;
      c.pump = std::move(pump);
      ApplyScope(c);
      c.out += waiting.handshake;
      c.phase = Phase::kDevTools;
      ServeFrames(c);  // Frames that came behind the upgrade.
      return;
    }
    case Waiting::Kind::kResolve: {
      // The agent behind the peer the kernel named (SO_PEERCRED), by Mac's
      // walk; identification only, it changes no gate.
      std::string handshake;
      if (!BuildWebSocketHandshake(waiting.head, capability, c.protocol,
                                   completion.agent_pid, &handshake)) {
        Respond(c, handshake);  // Checked before the walk; never expected.
        return;
      }
      c.out += handshake;
      c.phase = Phase::kControl;
      ServeFrames(c);  // Frames that came behind the upgrade.
      return;
    }
    case Waiting::Kind::kConsent:
      // Allowed, and the switch the answer turned on is on: as if it had
      // been on all along. Anything else is the switch's refusal (Windows
      // phi_control_server.cc:989-995, one answer for every refusal).
      if (completion.access != AgentAccessAnswer::kAllowed ||
          !switch_on.load()) {
        RefuseOff(c);
        return;
      }
      Route(c, waiting.head);
      if (c.phase == Phase::kDevTools || c.phase == Phase::kControl) {
        ServeFrames(c);  // Frames that came behind the request.
      }
      return;
  }
}

void AgentChannel::Core::ApplyScope(Connection& c) {
  const std::vector<int64_t> windows = OwnWindows();
  devtools->SetSessionScope(c.session, windows.data(),
                            static_cast<int>(windows.size()));
}

std::vector<int64_t> AgentChannel::Core::OwnWindows() const {
  // Every admitted connection holds the launch's one capability.
  auto it = applied.windows.find(capability);
  return it == applied.windows.end() ? std::vector<int64_t>() : it->second;
}

AgentPrincipal AgentChannel::Core::Principal(const Connection& c) const {
  AgentPrincipal principal{c.protocol, capability, kAgentSpaceCapability, {}};
  principal.connection = c.id;
  auto it = applied.tasks.find(capability);
  if (it != applied.tasks.end()) {
    principal.tasks = it->second;
  }
  return principal;
}

void AgentChannel::Core::Drain(Connection& c) {
  if (!c.pump) {
    return;
  }
  std::deque<std::string> messages;
  bool closed = false;
  bool overflow = false;
  c.pump->Take(&messages, &closed, &overflow);
  if (overflow) {
    c.dead = true;  // Not reading: dropped instead of the browser's memory.
    return;
  }
  if (c.phase != Phase::kDevTools) {
    return;
  }
  for (const std::string& json : messages) {
    // The answer to one of the channel's own captures: the
    // peer never asked, so it never sees it.
    if (const std::optional<int> id = ReservedReplyId(json)) {
      if (const auto own = c.unanswered.find(*id); own != c.unanswered.end()) {
        // That child session is gone, and its captures with it.
        if (IsSessionGone(json)) {
          std::erase_if(c.captures, [&own](const AgentCapture& capture) {
            return capture.session_id == own->second;
          });
        }
        c.unanswered.erase(own);
        continue;
      }
    }
    if (!c.captures.empty()) {
      if (const std::optional<AgentReplyTo> reply = ReadReplyTo(json)) {
        std::erase_if(c.captures, [&reply](const AgentCapture& capture) {
          return capture.id == reply->id &&
                 capture.session_id == reply->session_id;
        });
      }
    }
    c.out += WsFrame(kWsText, json);
  }
  if (c.out.size() > options.max_queued_bytes) {
    c.dead = true;
    return;
  }
  if (closed) {
    Respond(c, WsCloseFrame(1001));  // The target went away.
  }
}

Clock::time_point AgentChannel::Core::CaptureNow() const {
  return options.now ? options.now() : Clock::now();
}

// Chromium answers a capture of
// a page whose surface is never drawn, the hidden agent Browser's, only when
// a newer forced frame replaces its own; one capture of the channel's own,
// sent shortly after on the same session, releases it. Its reply never
// reaches the peer (Drain). Mac needs none: its agent window composites by
// itself (phi_window_state.cc:105-110).
// That one does not release an
// agent's capture sent while a dialog is open, as both wait for the parked
// renderer and end up on one frame. So while the agent's is unanswered, one
// more every capture_repeat_ms, for capture_repeat_limit_ms at most.
void AgentChannel::Core::SendFollowUps(Connection& c) {
  const Clock::time_point now = CaptureNow();
  if (c.phase != Phase::kDevTools) {
    c.follow_ups.clear();  // The session is ending: nothing more is sent.
    c.captures.clear();
    return;
  }
  std::erase_if(c.captures, [now](const AgentCapture& capture) {
    return now >= capture.give_up;
  });
  for (auto it = c.follow_ups.begin(); it != c.follow_ups.end();) {
    if (now < it->second.due) {
      ++it;
      continue;
    }
    const bool agent_waits =
        std::ranges::any_of(c.captures, [&it](const AgentCapture& capture) {
          return capture.session_id == it->first;
        });
    if (it->second.repeat && !agent_waits) {
      it = c.follow_ups.erase(it);
      continue;
    }
    const int id = c.next_follow_up;
    const std::string message = AgentFollowUpCapture(id, it->first);
    c.next_follow_up = c.next_follow_up == std::numeric_limits<int>::min()
                           ? kAgentReservedIdMax
                           : c.next_follow_up - 1;
    devtools->SendMessage(c.session, message.data(), message.size());
    c.unanswered.emplace(id, it->first);
    if (c.unanswered.size() > kMaxUnanswered) {
      // The oldest: ids count down, so the largest (until they wrap).
      c.unanswered.erase(std::prev(c.unanswered.end()));
    }
    if (!agent_waits) {
      it = c.follow_ups.erase(it);
      continue;
    }
    it->second = {now + std::chrono::milliseconds(options.capture_repeat_ms),
                  true};
    ++it;
  }
}

void AgentChannel::Core::Flush(Connection& c) {
  while (!c.out.empty()) {
    const ssize_t sent =
        send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
    if (sent > 0) {
      c.out.erase(0, static_cast<size_t>(sent));
      continue;
    }
    if (sent < 0 && errno == EINTR) {
      continue;
    }
    if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;  // POLLOUT brings us back.
    }
    c.dead = true;
    return;
  }
  if (c.phase == Phase::kClosing) {
    c.dead = true;
  }
}

void AgentChannel::Core::Teardown(Connection& c) {
  if (c.session != 0) {
    // Returns once no callback for the session runs; only then may the
    // pump go (phi_framework_api.h:1990-1992).
    devtools->CloseSession(c.session);
    c.session = 0;
  }
  c.pump.reset();
  if (c.fd >= 0) {
    close(c.fd);
    c.fd = -1;
  }
}

AgentChannel::AgentChannel(AgentChannelOptions options)
    : options_(std::move(options)) {}

AgentChannel::~AgentChannel() {
  if (host_) {
    host_->SetAgentTaskObserver(nullptr);
  }
  Stop();
}

void AgentChannel::SetUiPoster(UiPoster* poster) {
  if (ui_ || !poster) {
    return;
  }
  ui_ = std::make_shared<UiChannel>(poster);
  HoldUi(switch_on_);
}

void AgentChannel::SetTaskHost(AgentTaskHost* host) {
  if (host_ && host_ != host) {
    host_->SetAgentTaskObserver(nullptr);
  }
  host_ = host;
  if (core_) {
    core_->host = host;
  }
  if (host) {
    host->SetAgentTaskObserver(this);  // Tells the current state at once.
  }
}

void AgentChannel::SetAccessHost(AgentAccessHost* host) {
  access_host_ = host;
  if (core_) {
    core_->access_host = host;
  }
}

void AgentChannel::OnAgentTasksChanged(const AgentTaskSnapshot& snapshot) {
  snapshot_ = snapshot;
  if (core_) {
    core_->Publish(snapshot);
  }
}

void AgentChannel::OnAgentEvent(const std::string& owner,
                                const std::string& type,
                                const std::string& payload_json) {
  if (!core_) {
    return;
  }
  Completion event;
  event.event = true;
  event.owner = owner;
  event.type = type;
  event.payload = payload_json;
  core_->Complete(std::move(event));
}

void AgentChannel::HoldUi(bool hold) {
  // The UI thread polls only while someone holds the channel: while agent
  // control is on, so a turn costs a 20 ms poll only for users who turned
  // agents on.
  if (!ui_ || hold == ui_held_) {
    return;
  }
  if (hold) {
    ui_->Retain();
  } else {
    ui_->Release();
  }
  ui_held_ = hold;
}

bool AgentChannel::Start(std::shared_ptr<AgentDevTools> devtools,
                         const std::string& user_data_dir,
                         std::string_view xdg_runtime_dir) {
  if (core_ || !devtools) {
    return false;
  }
  AgentChannelOptions options = options_;
  if (!options.random) {
    options.random = &KernelRandom;
  }
  if (!options.process_table) {
    options.process_table = std::make_shared<ProcProcessTable>();
  }
  if (options.peer_uid == static_cast<uid_t>(-1)) {
    options.peer_uid = geteuid();
  }
  const std::optional<std::string> token = RandomHex(options.random);
  const std::optional<std::string> capability = RandomHex(options.random);
  if (!token || !capability) {
    std::fprintf(stderr,
                 "[PhiAgent] no random source; the agent channel is not "
                 "started\n");
    return false;
  }
  const std::optional<AgentSocketPaths> paths =
      ResolveAgentSocketPaths(user_data_dir, xdg_runtime_dir, geteuid());
  if (!paths || !PrepareSocketDirectory(paths->directory, geteuid())) {
    return false;
  }
  const int listen_fd = ListenAgentSocket(paths->socket);
  const int wake_fd =
      listen_fd < 0 ? -1 : eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  // Only after listen succeeded does the pointer file promise the socket.
  if (wake_fd < 0 || !WritePointerFile(paths->pointer, paths->socket, *token)) {
    if (listen_fd >= 0) {
      close(listen_fd);
    }
    if (wake_fd >= 0) {
      close(wake_fd);
    }
    RemoveAgentSocketFiles(*paths);
    return false;
  }
  paths_ = *paths;
  core_ = std::make_shared<Core>(std::move(options), std::move(devtools),
                                 listen_fd, wake_fd, *token, *capability);
  core_->resolver = std::make_shared<Resolver>(core_->options.process_table);
  core_->switch_on.store(switch_on_);
  core_->ui = ui_;
  core_->host = host_;
  core_->access_host = access_host_;
  core_->published = snapshot_;
  core_->generation = 1;
  resolver_thread_ = std::thread(
      [resolver = core_->resolver, weak = std::weak_ptr<Core>(core_)] {
        resolver->Run(
            [&weak](const Resolver::Job& job, std::optional<pid_t> agent) {
              if (const std::shared_ptr<Core> core = weak.lock()) {
                Completion completion;
                completion.connection = job.connection;
                completion.ticket = job.ticket;
                completion.agent_pid = agent;
                core->Complete(std::move(completion));
              }
            });
      });
  thread_ = std::thread([core = core_] { core->Run(); });
  // No path in the log.
  std::fprintf(stderr, "[PhiAgent] the agent channel is listening\n");
  return true;
}

void AgentChannel::SetSwitch(bool on) {
  const bool went_off = switch_on_ && !on;
  const bool touched = switch_on_ != on;
  switch_on_ = on;
  HoldUi(on);
  if (!core_) {
    return;
  }
  core_->switch_on.store(on);
  if (touched) {
    // A denial stands until the user touches the switch (Windows
    // phi_coordinator.cc:4880-4889).
    core_->denied.store(false);
  }
  if (went_off) {
    // Cut every connection that is open: the count moves, the I/O thread
    // wakes and looks (no lock is held across a write; the thread owns the
    // connections).
    Sever();
  }
}

void AgentChannel::Sever() {
  if (!core_) {
    return;
  }
  core_->cut_epoch.fetch_add(1);
  Wake(core_->wake_fd);
}

void AgentChannel::Stop() {
  if (!core_) {
    return;
  }
  core_->stopping.store(true);
  Wake(core_->wake_fd);
  bool finished = false;
  {
    std::unique_lock<std::mutex> lock(core_->done_mutex);
    finished = core_->done_cv.wait_for(
        lock, std::chrono::milliseconds(options_.stop_wait_ms),
        [this] { return core_->done; });
  }
  if (finished) {
    thread_.join();
  } else {
    // A thread stuck in a framework call (a discovery wait) is left to
    // finish on its own; it holds the core, never this object.
    std::fprintf(stderr, "[PhiAgent] the I/O thread did not stop in time\n");
    thread_.detach();
  }
  // A walk stuck on a file system that does not answer is not waited for
  // (Mac's stop leaves its auth queue alone, AgentCDPListener.swift:
  // 304-321); the thread holds the resolver and the table, and the core only
  // weakly.
  if (core_->resolver->Stop()) {
    resolver_thread_.join();
  } else {
    resolver_thread_.detach();
  }
  // The files go on this thread either way.
  RemoveAgentSocketFiles(paths_);
  paths_ = AgentSocketPaths();
  // What the UI thread still owes is dropped; the tasks posted there held
  // the core.
  if (ui_) {
    HoldUi(false);
    ui_->Shutdown();
  }
  core_.reset();
}

}  // namespace phi_client
