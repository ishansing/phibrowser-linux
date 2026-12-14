// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_CAPTURE_FILES_H_
#define CLIENT_AGENT_CAPTURE_FILES_H_

#include <sys/types.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The files of agentSpace.captureWindow:
// the page picture an agent names (webPath), which Phi reads, and the
// window picture Phi writes for it. Any thread.

// The largest page picture read: a capture of a 4096 x 4096 page as stored
// (uncompressed) PNG blocks is 64 MiB.
inline constexpr size_t kMaxAgentPagePictureBytes = size_t{64} << 20;

// Where the window pictures go: beside the agent channel's directory, with
// the same hash (agent_socket_files.h): $XDG_RUNTIME_DIR/phi-capture.<hash>,
// or without an absolute XDG_RUNTIME_DIR /tmp/phi-capture-<uid>.<hash>.
std::string ResolveAgentCaptureDirectory(std::string_view user_data_dir,
                                         std::string_view xdg_runtime_dir,
                                         uid_t uid);

// Writes `png` to a new file of mode 0600 in `directory`, under the name
// window-<128 random bits in hex>.png, created exclusively and never through
// a link. The directory is made (or checked to be) a real 0700 directory of
// `owner` first (PrepareSocketDirectory). The file's path, or nullopt with
// nothing left behind.
std::optional<std::string> WriteAgentCapture(const std::string& directory,
                                             uid_t owner,
                                             std::string_view png);

// Removes the window pictures in `directory` (the names WriteAgentCapture
// gives; nothing else); RemoveAgentCaptures also the directory when that
// leaves it empty. Either may find nothing there.
void ClearAgentCaptures(const std::string& directory);
void RemoveAgentCaptures(const std::string& directory);

// The directory of this run, for the exit handler: kept in a buffer that no
// static destructor frees before it runs. A path that does not fit is not
// kept (nothing is removed at exit then).
void RememberAgentCapturesForExit(const std::string& directory);
void RemoveRememberedAgentCaptures();

// The bytes of the agent's page picture at `path`: an absolute path, opened
// read-only and non-blocking (a FIFO or a device never holds the read), a
// regular file only, at most `max_bytes` long. nullopt otherwise: the verb
// then gives the picture without the page (Mac AgentSpaceRouter+
// Capture.swift:42, Windows phi_window_capture.cc:89-92).
std::optional<std::string> ReadAgentPagePicture(const std::string& path,
                                                size_t max_bytes);

}  // namespace phi_client

#endif  // CLIENT_AGENT_CAPTURE_FILES_H_
