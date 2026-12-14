// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/file_secret_store.h"

#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

bool ValidName(const std::string& name) {
  if (name.empty() || name == "." || name == "..") {
    return false;
  }
  for (char c : name) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

class FileSecretStore final : public SecretStore {
 public:
  explicit FileSecretStore(std::string dir) : dir_(std::move(dir)) {}

  bool Save(const std::string& name, const std::string& value) override {
    if (!ValidName(name)) {
      return false;
    }
    MakeDirectories(dir_);
    return port::WriteFileDurable(dir_ + "/" + name, value);
  }

  std::optional<std::string> Load(const std::string& name) override {
    if (!ValidName(name)) {
      return std::nullopt;
    }
    std::ifstream in(dir_ + "/" + name, std::ios::binary);
    if (!in) {
      return std::nullopt;
    }
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }

  bool Remove(const std::string& name) override {
    if (!ValidName(name)) {
      return false;
    }
    const std::string path = dir_ + "/" + name;
    return std::remove(path.c_str()) == 0 || errno == ENOENT;
  }

 private:
  std::string dir_;
};

}  // namespace

std::unique_ptr<SecretStore> NewFileSecretStore(const std::string& dir) {
  return std::make_unique<FileSecretStore>(dir);
}

}  // namespace phi_client
