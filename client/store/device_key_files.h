// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DEVICE_KEY_FILES_H_
#define CLIENT_STORE_DEVICE_KEY_FILES_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace phi_client {

// The data core's device key in a file, for FydeOS, where the user data
// directory is protected by cryptohome (<account dir>/sync-device-key, mode
// 0600). Windows keeps the device key in a file per account too (phibrowser-win
// client/phi_key_api_win.h: 98-103). Only standard headers here, so that every
// module of the client can include it.

// A fixed buffer for key bytes, overwritten with zeros (volatile writes, so
// the compiler keeps them) when it goes away or on Wipe(). Never copied.
class KeyBuffer {
 public:
  static constexpr size_t kCapacity = 64;
  // Told of the storage of every buffer right after it was overwritten:
  // the unit tests' view of the wipe. Never set in the product.
  using WipeObserver = void (*)(std::span<const uint8_t> storage);

  KeyBuffer() = default;
  KeyBuffer(const KeyBuffer&) = delete;
  KeyBuffer& operator=(const KeyBuffer&) = delete;
  ~KeyBuffer() { Wipe(); }

  // The whole storage, to be written; then SetSize says how much is used.
  std::span<uint8_t, kCapacity> storage() { return std::span(bytes_); }
  void SetSize(size_t size) { size_ = size < kCapacity ? size : kCapacity; }
  std::span<const uint8_t> bytes() const { return {bytes_, size_}; }

  void Wipe();

  static void SetWipeObserverForTesting(WipeObserver observer);

 private:
  uint8_t bytes_[kCapacity] = {};
  size_t size_ = 0;
};

enum class KeyFileRead { kFound, kAbsent, kUnreadable };

// Reads the key file at |path|: kFound calls |use| exactly once with its
// bytes (at most KeyBuffer::kCapacity of them: a longer file is found with
// its first ones, which are no key either), from a buffer that is wiped
// right after; a file of 0 bytes is found with none. kAbsent when there is
// no such file (ENOENT); kUnreadable on any other error (EACCES, EISDIR,
// EIO, ...), which must never be taken for "no key". |use| is not called
// for either.
KeyFileRead ReadKeyFile(
    const std::string& path,
    const std::function<void(std::span<const uint8_t>)>& use);

// Replaces the file at |path| with |bytes|, mode 0600, so that a crash
// leaves the old file or the whole new one (port::WriteFileDurable: a temp
// file, fsync, rename, fsync of the directory). False when it could not.
bool WriteKeyFile(const std::string& path, std::span<const uint8_t> bytes);

// The same durable replace for any small file: port::WriteFileDurable, for the
// modules that cannot include the core's port headers (client/store/data_core/:
// the cleanup record).
bool WriteFileDurably(const std::string& path, std::string_view data);

// Deletes the key file at |path| (the rotation's RETIRE); a file that is not
// there counts as deleted. False on any other error.
bool RemoveKeyFile(const std::string& path);

}  // namespace phi_client

#endif  // CLIENT_STORE_DEVICE_KEY_FILES_H_
