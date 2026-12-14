// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/json_dict_file.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "client/store/make_directories.h"
#include "port/store/phi_store_files.h"

namespace phi_client {

namespace {

// What a log line calls the file: the log goes into feedback reports, and the
// directories of the path name the user.
std::string BaseName(const std::string& path) {
  return path.substr(path.rfind('/') + 1);  // npos + 1 is 0.
}

}  // namespace

JsonDictFile::JsonDictFile(std::string path) : path_(std::move(path)) {}

void JsonDictFile::Load() {
  dict_ = base::DictValue();
  blocked_ = false;
  std::ifstream in(path_, std::ios::binary);
  if (!in && errno == ENOENT) {
    return;
  }
  std::string text;
  if (in) {
    text.assign((std::istreambuf_iterator<char>(in)),
                std::istreambuf_iterator<char>());
  }
  if (!in) {
    blocked_ = true;
    std::fprintf(stderr, "[PhiClient] %s could not be read; saves off\n",
                 BaseName(path_).c_str());
    return;
  }
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (parsed) {
    dict_ = std::move(*parsed);
    return;
  }
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
  const std::string aside = path_ + ".corrupt-" + std::to_string(now);
  if (std::rename(path_.c_str(), aside.c_str()) == 0) {
    std::fprintf(stderr,
                 "[PhiClient] %s is not a JSON object; set aside as %s\n",
                 BaseName(path_).c_str(), BaseName(aside).c_str());
  } else {
    std::fprintf(stderr,
                 "[PhiClient] %s is not a JSON object and could not be set "
                 "aside\n",
                 BaseName(path_).c_str());
  }
}

bool JsonDictFile::Save(base::DictValue next) {
  if (blocked_) {
    return false;
  }
  const std::optional<std::string> json = base::WriteJson(next);
  if (!json) {
    return false;
  }
  const size_t slash = path_.rfind('/');
  if (slash != std::string::npos && slash > 0) {
    MakeDirectories(path_.substr(0, slash));
  }
  if (!port::WriteFileDurable(path_, *json)) {
    std::fprintf(stderr, "[PhiClient] %s: write failed\n",
                 BaseName(path_).c_str());
    return false;
  }
  dict_ = std::move(next);
  return true;
}

}  // namespace phi_client
