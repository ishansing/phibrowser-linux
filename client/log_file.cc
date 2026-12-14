// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/log_file.h"

#include <asm-generic/ioctls.h>
#include <bits/time.h>
#include <bits/types/sigset_t.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace phi_client {

namespace {

// "phi-YYYY-MM-DD--HH-MM-SS-mmm.log"; '0' stands for a digit.
constexpr char kNameTemplate[] = "phi-0000-00-00--00-00-00-000.log";

bool IsLogFileName(const std::string& name) {
  if (name.size() != sizeof(kNameTemplate) - 1) {
    return false;
  }
  for (size_t i = 0; i < name.size(); ++i) {
    const bool digit = name[i] >= '0' && name[i] <= '9';
    if (kNameTemplate[i] == '0' ? !digit : name[i] != kNameTemplate[i]) {
      return false;
    }
  }
  return true;
}

// The log files in |directory|, oldest first (the names sort by age).
std::vector<std::string> LogFileNames(const std::string& directory) {
  std::vector<std::string> names;
  DIR* dir = opendir(directory.c_str());
  if (!dir) {
    return names;
  }
  while (const dirent* entry = readdir(dir)) {
    if (IsLogFileName(entry->d_name)) {
      names.emplace_back(entry->d_name);
    }
  }
  closedir(dir);
  std::sort(names.begin(), names.end());
  return names;
}

bool WriteAll(int fd, const char* data, size_t size) {
  while (size > 0) {
    const ssize_t written = write(fd, data, size);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    data += written;
    size -= static_cast<size_t>(written);
  }
  return true;
}

void WriteLine(int fd, const std::string& line) {
  WriteAll(fd, line.data(), line.size());
}

// Creates |directory| and the directories above it that are missing, each
// 0700; the last one is made 0700 also when it was there. Returns 0 or the
// errno of the step that failed.
int MakeDirectory(const std::string& directory) {
  for (size_t slash = directory.find('/', 1);;
       slash = directory.find('/', slash + 1)) {
    const std::string part = directory.substr(0, slash);
    if (mkdir(part.c_str(), 0700) != 0 && errno != EEXIST) {
      return errno;
    }
    if (slash == std::string::npos) {
      break;
    }
  }
  struct stat st = {};
  if (stat(directory.c_str(), &st) != 0) {
    return errno;
  }
  if (!S_ISDIR(st.st_mode)) {
    return ENOTDIR;
  }
  if (chmod(directory.c_str(), 0700) != 0) {
    return errno;
  }
  return 0;
}

timespec OneMillisecondLater(timespec when) {
  when.tv_nsec += 1000000;
  if (when.tv_nsec >= 1000000000) {
    when.tv_nsec -= 1000000000;
    ++when.tv_sec;
  }
  return when;
}

// The UTC time a log file name (IsLogFileName) holds.
bool ParseLogFileName(const std::string& name, timespec* when) {
  tm utc = {};
  int ms = 0;
  if (std::sscanf(name.c_str(), "phi-%4d-%2d-%2d--%2d-%2d-%2d-%3d.log",
                  &utc.tm_year, &utc.tm_mon, &utc.tm_mday, &utc.tm_hour,
                  &utc.tm_min, &utc.tm_sec, &ms) != 7) {
    return false;
  }
  utc.tm_year -= 1900;
  utc.tm_mon -= 1;
  when->tv_sec = timegm(&utc);
  when->tv_nsec = static_cast<long>(ms) * 1000000;
  return true;
}

timespec Now() {
  timespec now = {};
  clock_gettime(CLOCK_REALTIME, &now);
  return now;
}

}  // namespace

class LogFile::Impl {
 public:
  Impl(int target_fd, std::string directory, const LogFileOptions& options)
      : target_fd_(target_fd),
        directory_(std::move(directory)),
        options_(options) {}

  ~Impl() { CloseAll(); }

  // Opens the directory and the file, then takes over the descriptor. On
  // failure returns the reason and leaves the descriptor as it was.
  std::string Start() {
    if (const int error = MakeDirectory(directory_)) {
      return std::strerror(error);
    }
    if (const int error = OpenFirstFile()) {
      return std::strerror(error);
    }
    original_fd_ = fcntl(target_fd_, F_DUPFD_CLOEXEC, 3);
    if (original_fd_ < 0) {
      return std::strerror(errno);
    }
    int pipe_fds[2];
    int stop_fds[2];
    if (pipe2(pipe_fds, O_CLOEXEC) != 0) {
      return std::strerror(errno);
    }
    pipe_read_ = pipe_fds[0];
    if (pipe2(stop_fds, O_CLOEXEC) != 0) {
      close(pipe_fds[1]);
      return std::strerror(errno);
    }
    stop_read_ = stop_fds[0];
    stop_write_ = stop_fds[1];
    // A larger pipe absorbs a burst while the reader writes to the disk; the
    // default is kept when the system refuses.
    fcntl(pipe_read_, F_SETPIPE_SZ, 1024 * 1024);

    // The threads take no signal of the process (they inherit this mask): a
    // write to a closed terminal is an EPIPE for them, never a SIGPIPE, and
    // the process's signal handlers keep running on its own threads.
    sigset_t all;
    sigset_t old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    reader_ = std::thread(&Impl::ReadLoop, this);
    terminal_ = std::thread(&Impl::TerminalLoop, this);
    pthread_sigmask(SIG_SETMASK, &old, nullptr);

    // From here on the target is the pipe (without O_CLOEXEC: children
    // launched later inherit it as their standard error).
    while (dup2(pipe_fds[1], target_fd_) < 0 && errno == EINTR) {
    }
    close(pipe_fds[1]);
    running_ = true;
    return std::string();
  }

  void Stop() {
    if (!running_) {
      return;
    }
    running_ = false;
    // Whatever is written from now on goes straight to the terminal; what
    // was written before is in the pipe, and the reader takes exactly that.
    while (dup2(original_fd_, target_fd_) < 0 && errno == EINTR) {
    }
    WriteAll(stop_write_, "x", 1);
    reader_.join();
    {
      std::lock_guard<std::mutex> lock(queue_mutex_);
      done_ = true;
    }
    queue_ready_.notify_all();
    terminal_.join();
    CloseAll();
  }

  std::string path() const {
    std::lock_guard<std::mutex> lock(path_mutex_);
    return path_;
  }

 private:
  void ReadLoop() {
    std::vector<char> buffer(size_t{64} * 1024);
    bool pipe_open = true;
    for (;;) {
      pollfd fds[2] = {{pipe_open ? pipe_read_ : -1, POLLIN, 0},
                       {stop_read_, POLLIN, 0}};
      if (poll(fds, 2, -1) < 0) {
        if (errno == EINTR) {
          continue;
        }
        return;
      }
      if (fds[1].revents != 0) {
        DrainAvailable(buffer);
        return;
      }
      if (fds[0].revents != 0) {
        const ssize_t got = read(pipe_read_, buffer.data(), buffer.size());
        if (got > 0) {
          TakeChunk(buffer.data(), static_cast<size_t>(got));
        } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
          pipe_open = false;
        }
      }
    }
  }

  // At the stop: the bytes in the pipe at this moment, no more (a child that
  // goes on writing cannot keep the stop waiting).
  void DrainAvailable(std::vector<char>& buffer) {
    int available = 0;
    if (ioctl(pipe_read_, FIONREAD, &available) != 0) {
      return;
    }
    while (available > 0) {
      const ssize_t got =
          read(pipe_read_, buffer.data(),
               std::min(buffer.size(), static_cast<size_t>(available)));
      if (got <= 0) {
        return;
      }
      TakeChunk(buffer.data(), static_cast<size_t>(got));
      available -= static_cast<int>(got);
    }
  }

  // One read's bytes: to the file, then to the terminal's queue.
  void TakeChunk(const char* data, size_t size) {
    if (file_fd_ >= 0) {
      WriteToFile(data, size);
    }
    Queue(std::string(data, size));
  }

  // Each line gets the time its first byte was read; the rest is unchanged.
  void WriteToFile(const char* data, size_t size) {
    std::string out;
    out.reserve(size + 64);
    std::string prefix;
    for (size_t i = 0; i < size; ++i) {
      if (at_line_start_) {
        if (prefix.empty()) {
          prefix = LogLinePrefix(Now());
        }
        out += prefix;
        at_line_start_ = false;
      }
      out.push_back(data[i]);
      at_line_start_ = data[i] == '\n';
    }
    if (!WriteAll(file_fd_, out.data(), out.size())) {
      FileFailed(errno);
      return;
    }
    file_size_ += out.size();
    // Mac checks the size after each write and begins the next file at the
    // limit (DDFileLogger.m 3.9.0, lt_maybeRollLogFileDueToSize).
    if (file_size_ >= options_.max_file_bytes) {
      close(file_fd_);
      file_fd_ = -1;
      if (const int error = OpenNewFile()) {
        FileFailed(error);
        return;
      }
      // The rest of a line begun in the last file is headed again here.
      at_line_start_ = true;
    }
  }

  void FileFailed(int error) {
    if (file_fd_ >= 0) {
      close(file_fd_);
      file_fd_ = -1;
    }
    Queue("[PhiClient] log file: cannot write " + path() + ": " +
          std::strerror(error) + "; the log goes on to the terminal only\n");
  }

  void Queue(std::string bytes) {
    {
      std::lock_guard<std::mutex> lock(queue_mutex_);
      if (queued_bytes_ + bytes.size() > options_.terminal_queue_bytes) {
        return;  // Dropped for the terminal only; the file has it.
      }
      queued_bytes_ += bytes.size();
      queue_.push_back(std::move(bytes));
    }
    queue_ready_.notify_one();
  }

  void TerminalLoop() {
    for (;;) {
      std::string bytes;
      {
        std::unique_lock<std::mutex> lock(queue_mutex_);
        queue_ready_.wait(lock, [this] { return done_ || !queue_.empty(); });
        if (queue_.empty()) {
          return;
        }
        bytes = std::move(queue_.front());
        queue_.pop_front();
        queued_bytes_ -= bytes.size();
      }
      // A failed write (a closed terminal) loses these bytes for the
      // terminal only.
      WriteAll(original_fd_, bytes.data(), bytes.size());
    }
  }

  // Continues the newest file while it is under the limit, as Mac does at a
  // start (DDFileLogger.m 3.9.0, lt_shouldUseLogFile), or begins a new one.
  int OpenFirstFile() {
    const std::vector<std::string> names = LogFileNames(directory_);
    if (!names.empty()) {
      const std::string newest = directory_ + "/" + names.back();
      const int fd =
          open(newest.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC | O_NOFOLLOW);
      struct stat st = {};
      if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
          static_cast<uint64_t>(st.st_size) < options_.max_file_bytes &&
          fchmod(fd, 0600) == 0) {
        file_fd_ = fd;
        file_size_ = static_cast<uint64_t>(st.st_size);
        SetPath(newest);
        return 0;
      }
      if (fd >= 0) {
        close(fd);
      }
    }
    return OpenNewFile();
  }

  // A new file named by the time, later than every name there; then the
  // oldest files beyond the count are removed (Mac deletes after creating a
  // file, DDFileLogger.m 3.9.0, deleteOldLogFiles).
  int OpenNewFile() {
    std::vector<std::string> names = LogFileNames(directory_);
    timespec when = Now();
    // Later than the newest name even when the clock went back, so the
    // names keep sorting by age.
    timespec after = {};
    if (!names.empty() && ParseLogFileName(names.back(), &after)) {
      after = OneMillisecondLater(after);
      if (after.tv_sec > when.tv_sec ||
          (after.tv_sec == when.tv_sec && after.tv_nsec > when.tv_nsec)) {
        when = after;
      }
    }
    std::string name;
    int fd = -1;
    int error = EEXIST;
    // Another process's file of the same millisecond: the next one.
    for (int attempt = 0; fd < 0 && error == EEXIST && attempt < 1000;
         ++attempt, when = OneMillisecondLater(when)) {
      name = LogFileName(when);
      fd = open((directory_ + "/" + name).c_str(),
                O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600);
      error = fd < 0 ? errno : 0;
    }
    if (fd < 0) {
      return error;
    }
    file_fd_ = fd;
    file_size_ = 0;
    SetPath(directory_ + "/" + name);
    names.push_back(name);
    for (size_t i = 0; i + options_.max_files < names.size(); ++i) {
      unlink((directory_ + "/" + names[i]).c_str());
    }
    return 0;
  }

  void SetPath(std::string path) {
    std::lock_guard<std::mutex> lock(path_mutex_);
    path_ = std::move(path);
  }

  void CloseAll() {
    for (int* fd :
         {&file_fd_, &pipe_read_, &stop_read_, &stop_write_, &original_fd_}) {
      if (*fd >= 0) {
        close(*fd);
        *fd = -1;
      }
    }
  }

  const int target_fd_;
  const std::string directory_;
  const LogFileOptions options_;
  bool running_ = false;

  int original_fd_ = -1;
  int pipe_read_ = -1;
  int stop_read_ = -1;
  int stop_write_ = -1;
  std::thread reader_;
  std::thread terminal_;

  // The reader thread's own (and Start's, before it runs).
  int file_fd_ = -1;
  uint64_t file_size_ = 0;
  bool at_line_start_ = true;

  mutable std::mutex path_mutex_;
  std::string path_;

  std::mutex queue_mutex_;
  std::condition_variable queue_ready_;
  std::deque<std::string> queue_;
  size_t queued_bytes_ = 0;
  bool done_ = false;
};

std::unique_ptr<LogFile> LogFile::Start(int target_fd,
                                        const std::string& directory,
                                        const LogFileOptions& options) {
  auto impl = std::make_unique<Impl>(target_fd, directory, options);
  const std::string error = impl->Start();
  if (!error.empty()) {
    WriteLine(target_fd, "[PhiClient] log file: cannot use " + directory +
                             ": " + error + "\n");
    return nullptr;
  }
  return std::unique_ptr<LogFile>(new LogFile(std::move(impl)));
}

LogFile::LogFile(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

LogFile::~LogFile() {
  Stop();
}

void LogFile::Stop() {
  impl_->Stop();
}

std::string LogFile::path() const {
  return impl_->path();
}

std::string PhiLogsDirectory(const std::string& user_data_dir) {
  return user_data_dir + "/Phi/PhiLogs";
}

std::string LogLinePrefix(const timespec& when) {
  tm local = {};
  localtime_r(&when.tv_sec, &local);
  char date[32];
  char zone[8];
  strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &local);
  strftime(zone, sizeof(zone), "%z", &local);
  char prefix[64];
  std::snprintf(prefix, sizeof(prefix), "[%s.%03ld %s] ", date,
                when.tv_nsec / 1000000, zone);
  return prefix;
}

std::string LogFileName(const timespec& when) {
  tm utc = {};
  gmtime_r(&when.tv_sec, &utc);
  char stamp[32];
  strftime(stamp, sizeof(stamp), "%Y-%m-%d--%H-%M-%S", &utc);
  char name[64];
  std::snprintf(name, sizeof(name), "phi-%s-%03ld.log", stamp,
                when.tv_nsec / 1000000);
  return name;
}

}  // namespace phi_client
