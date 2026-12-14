// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/device_key_files.h"

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <string_view>

#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

std::atomic<KeyBuffer::WipeObserver>& Observer() {
  static std::atomic<KeyBuffer::WipeObserver> observer{nullptr};
  return observer;
}

}  // namespace

void KeyBuffer::Wipe() {
  volatile uint8_t* const storage = bytes_;
  for (size_t i = 0; i < kCapacity; ++i) {
    storage[i] = 0;
  }
  size_ = 0;
  if (const WipeObserver observer =
          Observer().load(std::memory_order_acquire)) {
    observer(std::span<const uint8_t>(bytes_, kCapacity));
  }
}

void KeyBuffer::SetWipeObserverForTesting(WipeObserver observer) {
  Observer().store(observer, std::memory_order_release);
}

KeyFileRead ReadKeyFile(
    const std::string& path,
    const std::function<void(std::span<const uint8_t>)>& use) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return errno == ENOENT ? KeyFileRead::kAbsent : KeyFileRead::kUnreadable;
  }
  KeyBuffer buffer;
  std::span<uint8_t> rest = buffer.storage();
  size_t size = 0;
  bool failed = false;
  while (!rest.empty()) {
    const ssize_t got = read(fd, rest.data(), rest.size());
    if (got < 0) {
      if (errno == EINTR) {
        continue;
      }
      failed = true;  // EISDIR, EIO, ...
      break;
    }
    if (got == 0) {
      break;
    }
    size += static_cast<size_t>(got);
    rest = rest.subspan(static_cast<size_t>(got));
  }
  close(fd);
  if (failed) {
    return KeyFileRead::kUnreadable;
  }
  buffer.SetSize(size);
  use(buffer.bytes());
  return KeyFileRead::kFound;
}

bool WriteKeyFile(const std::string& path, std::span<const uint8_t> bytes) {
  // A view of the caller's bytes: no copy of the key is made here.
  return port::WriteFileDurable(
      path, std::string_view(reinterpret_cast<const char*>(bytes.data()),
                             bytes.size()));
}

bool WriteFileDurably(const std::string& path, std::string_view data) {
  return port::WriteFileDurable(path, data);
}

bool RemoveKeyFile(const std::string& path) {
  return unlink(path.c_str()) == 0 || errno == ENOENT;
}

}  // namespace phi_client
