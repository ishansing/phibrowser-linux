// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/device_key_crypto.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "client/phi_key_crypto.h"

namespace phi_client {

namespace {

// Overwrites |bytes| with zeros before they are freed; volatile, so the
// compiler keeps the writes.
void Wipe(keys::Bytes& bytes) {
  volatile uint8_t* const data = bytes.data();
  for (size_t i = 0; i < bytes.size(); ++i) {
    data[i] = 0;
  }
}

}  // namespace

std::array<uint8_t, 32> X25519PublicKey(
    std::span<const uint8_t, 32> private_key) {
  keys::Bytes copy(private_key.begin(), private_key.end());
  const keys::Bytes public_key = keys::PublicKeyFor(copy);
  Wipe(copy);
  std::array<uint8_t, 32> out{};
  if (public_key.size() == out.size()) {
    std::copy(public_key.begin(), public_key.end(), out.begin());
  }
  return out;
}

std::array<uint8_t, 32> NewDeviceKey(std::span<uint8_t, 32> out) {
  keys::DeviceKeyPair pair = keys::GenerateDeviceKeyPair();
  std::array<uint8_t, 32> public_key{};
  if (pair.private_key.size() == out.size() &&
      pair.public_key.size() == public_key.size()) {
    std::copy(pair.private_key.begin(), pair.private_key.end(), out.begin());
    std::copy(pair.public_key.begin(), pair.public_key.end(),
              public_key.begin());
  }
  Wipe(pair.private_key);
  return public_key;
}

}  // namespace phi_client
