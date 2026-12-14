// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/feedback_log_snapshot.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

constexpr char kSystemLogs[] = "system_logs.txt";
constexpr char kPrimary[] = "logs/primary/";  // Mac :618.

// Mac Sentinel's failureStatus (FeedbackLogSnapshot.swift:236-239): the
// errno, not the system's localized text (it can name paths).
FeedbackLogFile Unavailable(const std::string& archive_path,
                            int error,
                            int64_t now) {
  FeedbackLogFile file;
  file.archive_path = archive_path;
  file.status = "unavailable_errno_" + std::to_string(error != 0 ? error : EIO);
  file.captured_at = now;
  return file;
}

// A copy in the job's directory (Mac writeArchiveItem, :1209-1233): the
// record when it is written, else the record of the failure. `original` is
// what the source had; the copy holds the bytes from `offset` on.
FeedbackLogFile Save(const std::string& job_root,
                     const std::string& archive_path,
                     const std::string& bytes,
                     int64_t original,
                     int64_t offset,
                     int64_t now) {
  const std::string relative = kPrimary + archive_path;
  const std::string destination = job_root + "/" + relative;
  errno = 0;
  if (!MakeDirectories(destination.substr(0, destination.rfind('/'))) ||
      !port::WriteFileDurable(destination, bytes)) {
    const int error = errno;
    ::unlink(destination.c_str());
    return Unavailable(archive_path, error, now);
  }
  FeedbackLogFile file;
  file.archive_path = archive_path;
  file.relative_path = relative;
  file.original_bytes = original;
  file.offset = offset;
  file.collected_bytes = static_cast<int64_t>(bytes.size());
  file.truncated = file.collected_bytes < original;
  file.status = bytes.empty() ? "empty" : "collected";
  file.captured_at = now;
  return file;
}

// Mac's items with inline data (the system logs here, and the texts of a
// log directory with nothing in it): the last kFeedbackLogBytes.
FeedbackLogFile SaveText(const std::string& job_root,
                         const std::string& archive_path,
                         const std::string& text,
                         int64_t now) {
  const size_t length =
      std::min(text.size(), static_cast<size_t>(kFeedbackLogBytes));
  const size_t offset = text.size() - length;
  return Save(job_root, archive_path, text.substr(offset),
              static_cast<int64_t>(text.size()), static_cast<int64_t>(offset),
              now);
}

// The last kFeedbackLogBytes of the file, as it is when it is opened (Mac
// :619-632): a file that grows or is replaced by a rotation afterwards is
// taken as it was.
FeedbackLogFile SaveLog(const std::string& phi_logs_dir,
                        const std::string& name,
                        const std::string& job_root,
                        int64_t now,
                        const FeedbackLogHooks& hooks) {
  const std::string archive_path = "PhiLogs/" + name;
  const int fd = ::open((phi_logs_dir + "/" + name).c_str(),
                        O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) {
    return Unavailable(archive_path, errno, now);
  }
  struct stat st = {};
  if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    const int error = S_ISREG(st.st_mode) ? errno : EINVAL;
    ::close(fd);
    return Unavailable(archive_path, error, now);
  }
  if (hooks.after_open) {
    hooks.after_open();
  }
  const int64_t size = st.st_size;
  const int64_t length = std::min(size, kFeedbackLogBytes);
  const int64_t offset = size - length;
  std::string bytes(static_cast<size_t>(length), '\0');
  size_t got = 0;
  while (got < bytes.size()) {
    const ssize_t n =
        ::pread(fd, bytes.data() + got, bytes.size() - got,
                static_cast<off_t>(offset) + static_cast<off_t>(got));
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0) {
      const int error = errno;
      ::close(fd);
      return Unavailable(archive_path, error, now);
    }
    if (n == 0) {
      break;  // The file shrank: what is there is what is taken.
    }
    got += static_cast<size_t>(n);
  }
  ::close(fd);
  bytes.resize(got);
  return Save(job_root, archive_path, bytes, size, offset, now);
}

}  // namespace

PhiLogChoice ChoosePhiLog(const std::string& directory) {
  PhiLogChoice choice;
  DIR* dir = ::opendir(directory.c_str());
  if (!dir) {
    if (errno == ENOENT || errno == ENOTDIR) {
      choice.kind = PhiLogChoice::Kind::kMissing;
    } else {
      choice.kind = PhiLogChoice::Kind::kUnreadable;
      choice.error = errno;
    }
    return choice;
  }
  bool found = false;
  struct timespec best_time = {};
  // Mac :1003-1009: the newest modification time; equal times, the path
  // that sorts first.
  while (const struct dirent* entry = ::readdir(dir)) {
    const std::string name = entry->d_name;
    struct stat st = {};
    if (name == "." || name == ".." ||
        ::fstatat(::dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode)) {
      continue;
    }
    const bool newer = st.st_mtim.tv_sec != best_time.tv_sec
                           ? st.st_mtim.tv_sec > best_time.tv_sec
                       : st.st_mtim.tv_nsec != best_time.tv_nsec
                           ? st.st_mtim.tv_nsec > best_time.tv_nsec
                           : name < choice.name;
    if (!found || newer) {
      found = true;
      best_time = st.st_mtim;
      choice.name = name;
    }
  }
  ::closedir(dir);
  choice.kind = found ? PhiLogChoice::Kind::kFile : PhiLogChoice::Kind::kEmpty;
  return choice;
}

std::vector<FeedbackLogFile> CaptureFeedbackLogs(
    const std::string& phi_logs_dir,
    const std::string& system_logs,
    const std::string& job_root,
    int64_t now,
    const FeedbackLogHooks& hooks) {
  std::vector<FeedbackLogFile> files;
  if (!system_logs.empty()) {
    files.push_back(SaveText(job_root, kSystemLogs, system_logs, now));
  }
  const PhiLogChoice choice = ChoosePhiLog(phi_logs_dir);
  switch (choice.kind) {
    case PhiLogChoice::Kind::kMissing:
      files.push_back(SaveText(job_root, "PhiLogs/missing.txt",
                               kFeedbackPhiLogsMissingText, now));
      break;
    case PhiLogChoice::Kind::kEmpty:
      files.push_back(SaveText(job_root, "PhiLogs/empty.txt",
                               kFeedbackPhiLogsEmptyText, now));
      break;
    case PhiLogChoice::Kind::kUnreadable:
      files.push_back(Unavailable("PhiLogs/", choice.error, now));
      break;
    case PhiLogChoice::Kind::kFile:
      files.push_back(SaveLog(phi_logs_dir, choice.name, job_root, now, hooks));
      break;
  }
  return files;
}

}  // namespace phi_client
