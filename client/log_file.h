// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef PHI_CLIENT_CLIENT_LOG_FILE_H_
#define PHI_CLIENT_CLIENT_LOG_FILE_H_

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <memory>
#include <string>

namespace phi_client {

// The browser's log file: everything written to one
// descriptor of this process (the standard error) from Start on also goes to
// a file in a directory, each line headed by the local time; the descriptor's
// original target (the terminal) keeps getting the same bytes in the same
// order. Mac writes its log to <user data dir>/Phi/PhiLogs with CocoaLumberjack
// (phibrowser-mac Sources/Utilities/Logging/Logging.swift:116-154): 5 MB a
// file, 7 files, rotated by size only, the newest file continued at a start
// while it is under the limit (DDFileLogger.m 3.9.0, lt_shouldUseLogFile).
//
// How: the descriptor is pointed at a pipe. A reader thread writes what
// arrives to the file and queues it for a terminal thread, which writes it to
// the original target. A slow, stopped or closed terminal therefore only
// loses bytes on the terminal (the queue is bounded); writers never wait for
// it, and the file still gets them.
struct LogFileOptions {
  // A file is closed once a write takes it to this size; the next is begun.
  uint64_t max_file_bytes = uint64_t{5} * 1024 * 1024;
  // Files kept in the directory, the current one included.
  size_t max_files = 7;
  // Bytes waiting for the terminal; more are dropped for the terminal only.
  size_t terminal_queue_bytes = size_t{1024} * 1024;
};

class LogFile {
 public:
  // Takes over |target_fd|: opens (creating it, 0700) |directory| and the file
  // to write (0600), then points |target_fd| at the pipe. Returns null, after
  // writing one line that says why to |target_fd|, when the directory or the
  // file cannot be used; |target_fd| is then left as it was.
  static std::unique_ptr<LogFile> Start(int target_fd,
                                        const std::string& directory,
                                        const LogFileOptions& options = {});

  // Stops (see Stop).
  ~LogFile();

  LogFile(const LogFile&) = delete;
  LogFile& operator=(const LogFile&) = delete;

  // Points |target_fd| back at its original target, then writes everything
  // that had been written to it until then to the file and to the terminal,
  // and closes the file. No timer: it waits for the terminal as a direct
  // write would. Further calls do nothing.
  void Stop();

  // The file being written (the newest one).
  std::string path() const;

 private:
  class Impl;
  explicit LogFile(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

// Where the browser's log files are: <user data dir>/Phi/PhiLogs (Mac
// Logging.swift:149-154, getLogsDirectory). The feedback report reads the
// same directory (client/feedback_log_snapshot.h).
std::string PhiLogsDirectory(const std::string& user_data_dir);

// The head of a line in the file: "[YYYY-MM-DD HH:MM:SS.mmm +HHMM] " in the
// local time zone (Mac's PhiLogFormatter.swift:17,29 brackets the same
// date and time; the offset is added here).
std::string LogLinePrefix(const timespec& when);

// The name of a log file begun at |when|: "phi-YYYY-MM-DD--HH-MM-SS-mmm.log"
// in UTC (Mac's DDLogFileManagerDefault names files by the same UTC stamp),
// so names sort by age.
std::string LogFileName(const timespec& when);

}  // namespace phi_client

#endif  // PHI_CLIENT_CLIENT_LOG_FILE_H_
