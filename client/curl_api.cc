// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/curl_api.h"

#include <dlfcn.h>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace phi_client {

namespace {

// curl_version_info_data, the first fields (curl.h; stable since 7.12).
struct VersionInfo {
  int age;
  const char* version;
  unsigned version_num;
  const char* host;
  int features;
  const char* ssl_version;
};

constexpr unsigned kMinimumVersion = 0x074400;  // 7.68.0: curl_multi_wakeup.
constexpr int kVersionFeatureSsl = 1 << 2;
constexpr long kGlobalDefault = 3;  // CURL_GLOBAL_DEFAULT.

template <typename Fn>
bool Find(void* handle, const char* name, Fn* out) {
  void* symbol = dlsym(handle, name);
  *out = reinterpret_cast<Fn>(symbol);
  return symbol != nullptr;
}

std::shared_ptr<const CurlApi> TryOne(const std::string& soname,
                                      std::string* why) {
  void* handle = dlopen(soname.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    const char* message = dlerror();
    *why = soname + ": " + (message ? message : "cannot be opened");
    return nullptr;
  }
  auto api = std::make_shared<CurlApi>();
  const VersionInfo* (*version_info)(int) = nullptr;
  const char* missing = nullptr;
#define PHI_FIND(field, name)                       \
  if (!missing && !Find(handle, name, &api->field)) \
    missing = name;
  PHI_FIND(global_init, "curl_global_init")
  PHI_FIND(easy_init, "curl_easy_init")
  PHI_FIND(easy_cleanup, "curl_easy_cleanup")
  PHI_FIND(easy_setopt, "curl_easy_setopt")
  PHI_FIND(easy_getinfo, "curl_easy_getinfo")
  PHI_FIND(easy_strerror, "curl_easy_strerror")
  PHI_FIND(slist_append, "curl_slist_append")
  PHI_FIND(slist_free_all, "curl_slist_free_all")
  PHI_FIND(multi_init, "curl_multi_init")
  PHI_FIND(multi_cleanup, "curl_multi_cleanup")
  PHI_FIND(multi_add_handle, "curl_multi_add_handle")
  PHI_FIND(multi_remove_handle, "curl_multi_remove_handle")
  PHI_FIND(multi_perform, "curl_multi_perform")
  PHI_FIND(multi_poll, "curl_multi_poll")
  PHI_FIND(multi_wakeup, "curl_multi_wakeup")
  PHI_FIND(multi_info_read, "curl_multi_info_read")
#undef PHI_FIND
  if (!missing && !Find(handle, "curl_version_info", &version_info)) {
    missing = "curl_version_info";
  }
  if (missing) {
    *why = soname + ": has no " + missing;
    dlclose(handle);
    return nullptr;
  }
  const VersionInfo* info = version_info(0);
  if (!info || !info->version || info->version_num < kMinimumVersion) {
    *why = soname + ": version " +
           (info && info->version ? info->version : "?") +
           " is older than 7.68";
    dlclose(handle);
    return nullptr;
  }
  if (!(info->features & kVersionFeatureSsl) || !info->ssl_version) {
    *why = soname + ": built without TLS";
    dlclose(handle);
    return nullptr;
  }
  api->version = info->version;
  api->ssl_version = info->ssl_version;
  api->soname = soname;
  // Thread safe since 7.84; once is enough. A library that cannot start is
  // not used.
  if (api->global_init(kGlobalDefault) != 0) {
    *why = soname + ": curl_global_init failed";
    dlclose(handle);
    return nullptr;
  }
  return api;
}

}  // namespace

std::shared_ptr<const CurlApi> CurlApi::Load(
    const std::vector<std::string>& sonames,
    std::string* error) {
  static std::mutex mutex;
  static std::map<std::string, std::shared_ptr<const CurlApi>> cache;
  std::lock_guard<std::mutex> lock(mutex);
  std::string reasons;
  for (const std::string& soname : sonames) {
    auto found = cache.find(soname);
    if (found != cache.end()) {
      return found->second;
    }
    std::string why;
    std::shared_ptr<const CurlApi> api = TryOne(soname, &why);
    if (api) {
      cache[soname] = api;
      return api;
    }
    reasons += (reasons.empty() ? "" : "; ") + why;
  }
  if (error) {
    *error = reasons.empty() ? "no library names to try" : reasons;
  }
  return nullptr;
}

const std::vector<std::string>& CurlApi::DefaultSonames() {
  // The OpenSSL build first: Ubuntu and Debian ship both; Fedora and Arch
  // ship libcurl.so.4 only.
  static const std::vector<std::string> kNames = {"libcurl.so.4",
                                                  "libcurl-gnutls.so.4"};
  return kNames;
}

}  // namespace phi_client
