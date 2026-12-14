// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The platform's X25519 helper for the device key:
// client/store/device_key_crypto over the shared core's
// phi_key_crypto. The vectors are the public ones of RFC 7748 section 6.1.

#include "client/store/device_key_crypto.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Key = std::array<uint8_t, 32>;

Key FromHex(std::string_view hex) {
  Key key{};
  auto nibble = [](char c) -> uint8_t {
    return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10);
  };
  for (size_t i = 0; i < key.size() && 2 * i + 1 < hex.size(); ++i) {
    key[i] = static_cast<uint8_t>((nibble(hex[2 * i]) << 4) |
                                  nibble(hex[2 * i + 1]));
  }
  return key;
}

// RFC 7748 section 6.1: Alice's and Bob's private keys give their public
// keys.
TEST(DeviceKeyCryptoTest, PublicKeysOfTheRfc7748Vectors) {
  const Key alice_private = FromHex(
      "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
  const Key alice_public = FromHex(
      "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
  const Key bob_private = FromHex(
      "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
  const Key bob_public = FromHex(
      "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
  EXPECT_EQ(alice_public, X25519PublicKey(alice_private));
  EXPECT_EQ(bob_public, X25519PublicKey(bob_private));
}

// A new key is 32 random bytes and comes with its public key, the one the
// helper computes from it; two new keys differ (Mac PhiKeyCrypto.swift:20-22,
// generateDeviceKeyPair: Curve25519.KeyAgreement.PrivateKey() and its
// publicKey).
TEST(DeviceKeyCryptoTest, ANewKeyIsFreshAndComesWithItsPublicKey) {
  Key first{};
  Key second{};
  const Key first_public = NewDeviceKey(first);
  const Key second_public = NewDeviceKey(second);
  EXPECT_NE(Key{}, first);
  EXPECT_NE(first, second);
  EXPECT_EQ(X25519PublicKey(first), first_public);
  EXPECT_EQ(X25519PublicKey(second), second_public);
  EXPECT_NE(first_public, second_public);
}

}  // namespace
}  // namespace phi_client
