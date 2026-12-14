// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auth_wiring.h"

#include <sys/random.h>
#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/auth_codec.h"
#include "client/auth_session.h"
#include "client/cached_secret_store.h"
#include "client/curl_http_client.h"
#include "client/secret_service_store.h"
#include "client/secret_store.h"
#include "client/store/file_secret_store.h"

namespace phi_client {

namespace {

// Random bytes from the kernel; empty on failure (AuthSession then starts no
// sign-in). Never `rand`: these are PKCE verifiers and states.
std::string KernelRandom(size_t count) {
  std::string out(count, '\0');
  size_t done = 0;
  while (done < count) {
    const ssize_t got = getrandom(out.data() + done, count - done, 0);
    if (got <= 0) {
      return std::string();
    }
    done += static_cast<size_t>(got);
  }
  return out;
}

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
bool IsLoopbackHost(std::string_view host) {
  return host == "127.0.0.1" || host == "localhost" || host == "[::1]";
}
#endif

}  // namespace

std::optional<std::string> SwitchValue(const std::vector<std::string>& args,
                                       std::string_view name) {
  const std::string prefix = "--" + std::string(name) + "=";
  std::optional<std::string> found;
  for (size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--") {
      break;
    }
    if (args[i].compare(0, prefix.size(), prefix) == 0) {
      found = args[i].substr(prefix.size());
    }
  }
  return found;
}

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
std::optional<AuthConfig> TestAuthConfig(std::string_view value) {
  constexpr std::string_view kHttp = "http://";
  if (value.substr(0, kHttp.size()) != kHttp) {
    return std::nullopt;
  }
  const std::string_view authority = value.substr(kHttp.size());
  // host:port and nothing after it: no path, no credentials.
  const size_t colon = authority.rfind(':');
  if (colon == std::string_view::npos || colon == 0 ||
      colon + 1 >= authority.size() ||
      authority.find_first_of("/?#@") != std::string_view::npos) {
    return std::nullopt;
  }
  if (!IsLoopbackHost(authority.substr(0, colon))) {
    return std::nullopt;
  }
  for (char c : authority.substr(colon + 1)) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
  }
  if (authority.size() - colon - 1 > 5) {
    return std::nullopt;
  }
  AuthConfig config = StagingAuthConfig();
  config.domain = std::string(authority);
  config.scheme = "http";
  return config;
}
#endif

AuthConfig ChannelAuthConfig() {
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  return ProductionAuthConfig();
#else
  return StagingAuthConfig();
#endif
}

const char* SyncBackendName() {
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  return "production";
#else
  return "staging";
#endif
}

std::optional<AuthConfig> AuthTestConfigFromArgs(
    const std::vector<std::string>& args) {
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  (void)args;
  return std::nullopt;
#else
  constexpr char kSwitch[] = "phi-auth-test-origin";
  const std::optional<std::string> origin = SwitchValue(args, kSwitch);
  if (!origin) {
    return std::nullopt;
  }
  std::optional<AuthConfig> test = TestAuthConfig(*origin);
  if (!test) {
    std::fprintf(stderr,
                 "[PhiClient] --%s is not a loopback http origin: ignored\n",
                 kSwitch);
  }
  return test;
#endif
}

TokenStoreWiring ChooseTokenStoreForUiThread(
    std::string_view lsb_release,
    const std::string& cryptohome_dir) {
  TokenStoreWiring wiring;
  if (IsFydeOs(lsb_release)) {
    wiring.storage = ChooseTokenStorage(/*keyring_available=*/false,
                                        /*on_fydeos=*/true);
    wiring.store = NewFileSecretStore(cryptohome_dir);
  }
  return wiring;
}

std::string UserDataScope(const std::string& user_data_dir) {
  std::string path = user_data_dir;
  while (path.size() > 1 && path.back() == '/') {
    path.pop_back();
  }
  const std::array<uint8_t, 32> digest = Sha256(path);
  return base::HexEncodeLower(base::span<const uint8_t>(digest).first(16));
}

CurlHttpOptions ProductHttpOptions() {
  CurlHttpOptions options;
  options.log = [](const std::string& line) {
    std::fprintf(stderr, "[PhiClient] %s\n", line.c_str());
  };
  return options;
}

AuthWiring::AuthWiring(phi_framework::PhiLinuxShellHost* host,
                       const std::vector<std::string>& args)
    : args_(args), poster_(host), channel_(&poster_) {
  config_ = ChannelAuthConfig();
  if (std::optional<AuthConfig> test = AuthTestConfigFromArgs(args)) {
    config_ = *test;
    std::fprintf(stderr, "[PhiClient] sign-in goes to the test tenant\n");
  }
  http_ = std::make_unique<CurlHttpClient>(&channel_, ProductHttpOptions());
}

void AuthWiring::FlushTokenWrites() {
  if (cached_) {
    cached_->Flush();
  }
}

AuthSession* AuthWiring::Start(const std::string& user_data_dir) {
  if (session_) {
    return session_.get();
  }
  const std::string lsb_release = ReadLsbRelease();
  const std::string cryptohome_dir = user_data_dir + "/Phi";
  TokenStorage session_storage = TokenStorage::kNone;
  if (IsFydeOs(lsb_release)) {
    storage_ = ChooseTokenStoreForUiThread(lsb_release, cryptohome_dir);
    session_storage = storage_.storage;
  } else {
    // The keyring is read once on a worker; what to show first waits for that
    // read and nothing is shown meanwhile. libdbus is loaded at run
    // time: a machine without it is a machine without a keyring, and a
    // keyring with no default collection or a locked one is none either, with
    // nothing asked of the user.
    SecretServiceOptions options;
    options.refuse_thread = std::this_thread::get_id();
    options.user_data_scope = UserDataScope(user_data_dir);
    auto cached = std::make_unique<CachedSecretStore>(
        [lsb_release, cryptohome_dir, options] {
          return OpenTokenStore(lsb_release, cryptohome_dir, options);
        },
        std::vector<std::string>{kSessionSecretName}, kSessionSignedOutMarker,
        // From the worker: the framework's PostTask is for the UI thread
        // only, the channel carries closures from any thread. It runs them
        // while a write is queued (Retain at the queueing, Release when done).
        [this](std::function<void()> task) { channel_.Post(std::move(task)); },
        CachedSecretStore::WriteHooks{[this] { channel_.Retain(); },
                                      [this] { channel_.Release(); }});
    cached->SetOutcomeHandler([this](WriteOutcome outcome) {
      if (outcome_) {
        outcome_(outcome);
      }
    });
    cached->WaitForFirstRead();
    std::fprintf(stderr, "[PhiClient] token storage: %s\n",
                 cached->storage() == TokenStorage::kKeyring
                     ? "keyring"
                     : cached->why().c_str());
    cached_ = cached.get();
    storage_.storage = cached->storage();
    storage_.store = std::move(cached);
    // The session saves through the store whatever the first look found: a
    // keyring that was locked at start may be usable when a sign-in writes
    // the token; the store looks again then and stays quiet if not.
    session_storage = TokenStorage::kKeyring;
  }
  session_ =
      std::make_unique<AuthSession>(config_, http_.get(), storage_.store.get(),
                                    session_storage, &KernelRandom);
  return session_.get();
}

}  // namespace phi_client
