// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CURL_API_H_
#define CLIENT_CURL_API_H_

#include <memory>
#include <string>
#include <vector>

namespace phi_client {

// The few libcurl entry points the HTTP client uses, found with dlopen at
// run time so that a machine without libcurl loads libphi_client.so all the
// same. No curl header is needed: the
// declarations and option numbers below are libcurl's stable ABI (curl.h,
// multi.h, easy.h of 7.x and 8.x). Handles are opaque pointers.
struct CurlApi {
  using Code = int;  // CURLcode, CURLMcode.

  Code (*global_init)(long flags);
  void* (*easy_init)();
  void (*easy_cleanup)(void* easy);
  Code (*easy_setopt)(void* easy, int option, ...);
  Code (*easy_getinfo)(void* easy, int info, ...);
  const char* (*easy_strerror)(Code code);
  void* (*slist_append)(void* list, const char* text);
  void (*slist_free_all)(void* list);
  void* (*multi_init)();
  Code (*multi_cleanup)(void* multi);
  Code (*multi_add_handle)(void* multi, void* easy);
  Code (*multi_remove_handle)(void* multi, void* easy);
  Code (*multi_perform)(void* multi, int* running);
  Code (*multi_poll)(void* multi,
                     void* extra_fds,
                     unsigned extra_nfds,
                     int timeout_ms,
                     int* numfds);
  Code (*multi_wakeup)(void* multi);
  // The multi interface's message queue: a CURLMsg {int msg; void* easy;
  // union {void*; int result}}, or null. `queued` is set to what remains.
  void* (*multi_info_read)(void* multi, int* queued);

  std::string version;      // "8.5.0"
  std::string ssl_version;  // "OpenSSL/3.0.13", "GnuTLS/3.8.3"; never empty
  std::string soname;       // The library that was loaded.

  // Loads the first of `sonames` that opens and has every entry point, a
  // version of 7.68 or later (curl_multi_wakeup) and a TLS back end. RTLD_NOW |
  // RTLD_LOCAL, never RTLD_DEEPBIND (it crashes the browser: NETWORK-PATH-
  // EXPERIMENTS-2026-11-21 section 1.3). Null when none does, with the
  // reason of each attempt in `*error`. The library stays loaded for the
  // life of the process. Thread safe; the result is cached per list.
  static std::shared_ptr<const CurlApi> Load(
      const std::vector<std::string>& sonames,
      std::string* error);

  // What Load is given by default.
  static const std::vector<std::string>& DefaultSonames();
};

}  // namespace phi_client

#endif  // CLIENT_CURL_API_H_
