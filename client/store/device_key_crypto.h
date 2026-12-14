// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DEVICE_KEY_CRYPTO_H_
#define CLIENT_STORE_DEVICE_KEY_CRYPTO_H_

#include <array>
#include <cstdint>
#include <span>

namespace phi_client {

// The X25519 device key of the data core's sync, as the platform computes
// it (the kernel under datacore/ computes no key): over the shared core's
// phi_client::keys (phi-client-core core/client/phi_key_crypto.h), which
// is BoringSSL's X25519, the form Mac's CryptoKit keys have
// (Curve25519.KeyAgreement, 32-byte raw representations). Only standard
// headers here, so that every module of the client can include it.

// The public key of the raw private key |private_key|.
std::array<uint8_t, 32> X25519PublicKey(
    std::span<const uint8_t, 32> private_key);

// Writes a new random private key into |out| and returns its public key
// (Mac PhiKeyCrypto.swift:20-22, generateDeviceKeyPair). The caller wipes
// |out| when done with it. The shared module always makes 32-byte keys.
std::array<uint8_t, 32> NewDeviceKey(std::span<uint8_t, 32> out);

}  // namespace phi_client

#endif  // CLIENT_STORE_DEVICE_KEY_CRYPTO_H_
