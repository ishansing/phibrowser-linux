// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_SECRET_H_
#define DATACORE_SYNC_SECRET_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace phi_datacore::sync {

// The bytes of one secret (a device private key) on their way between the
// platform's secret store and the core (phi_core.h, "Secrets"). It owns its
// bytes and is never copied: a move hands the storage over, leaving the
// source empty. The storage is overwritten with zeros (volatile writes, so
// the compiler keeps them) before it is freed: on destruction, when
// another secret is moved in, and on Wipe(). It has no stream operator and
// no conversion to text: the bytes reach a log line or a std::string only
// by someone copying them out on purpose.
class SecretBytes {
 public:
  // Told of the storage of every secret right before it is freed, after
  // it was overwritten: the unit tests' view of the wipe. Never set in the
  // product.
  using FreeObserver = void (*)(std::span<const uint8_t> storage);

  SecretBytes() = default;
  // A copy of |bytes| (none for an empty span).
  explicit SecretBytes(std::span<const uint8_t> bytes)
      : bytes_(bytes.empty() ? nullptr
                             : std::make_unique<uint8_t[]>(bytes.size())),
        size_(bytes.size()) {
    for (size_t i = 0; i < size_; ++i) {
      bytes_[i] = bytes[i];
    }
  }
  SecretBytes(SecretBytes&& other) noexcept
      : bytes_(std::move(other.bytes_)), size_(std::exchange(other.size_, 0)) {}
  SecretBytes& operator=(SecretBytes&& other) noexcept {
    if (this != &other) {
      Wipe();
      bytes_ = std::move(other.bytes_);
      size_ = std::exchange(other.size_, 0);
    }
    return *this;
  }
  SecretBytes(const SecretBytes&) = delete;
  SecretBytes& operator=(const SecretBytes&) = delete;
  ~SecretBytes() { Wipe(); }

  std::span<const uint8_t> bytes() const { return {bytes_.get(), size_}; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

  // Overwrites the bytes with zeros and frees them; the secret is empty
  // afterwards.
  void Wipe() {
    if (!bytes_) {
      size_ = 0;
      return;
    }
    volatile uint8_t* const storage = bytes_.get();
    for (size_t i = 0; i < size_; ++i) {
      storage[i] = 0;
    }
    if (const FreeObserver observer =
            Observer().load(std::memory_order_acquire)) {
      observer(std::span<const uint8_t>(bytes_.get(), size_));
    }
    bytes_.reset();
    size_ = 0;
  }

  static void SetFreeObserverForTesting(FreeObserver observer) {
    Observer().store(observer, std::memory_order_release);
  }

 private:
  static std::atomic<FreeObserver>& Observer() {
    static std::atomic<FreeObserver> observer{nullptr};
    return observer;
  }

  std::unique_ptr<uint8_t[]> bytes_;
  size_t size_ = 0;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_SECRET_H_
