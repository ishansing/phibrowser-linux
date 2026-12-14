// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/i18n.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "client/i18n_catalog.h"

namespace phi_client::i18n {

namespace {

// The index into Catalogs() of the language shown; 0 is English
// (gen-i18n-catalog.py writes it first).
std::atomic<size_t> g_language{0};

std::optional<std::string_view> Find(std::span<const CatalogEntry> entries,
                                     std::string_view key) {
  const auto found =
      std::lower_bound(entries.begin(), entries.end(), key,
                       [](const CatalogEntry& entry, std::string_view k) {
                         return entry.key < k;
                       });
  if (found == entries.end() || found->key != key) {
    return std::nullopt;
  }
  return found->text;
}

}  // namespace

std::string_view T(std::string_view key) {
  const std::span<const Catalog> catalogs = Catalogs();
  const size_t language = g_language.load(std::memory_order_relaxed);
  if (language != 0) {
    if (auto text = Find(catalogs[language].entries, key)) {
      return *text;
    }
  }
  return Find(catalogs[0].entries, key).value_or(key);
}

std::string Tf(std::string_view key,
               std::initializer_list<std::string_view> args) {
  return Format(T(key), args);
}

std::string Tn(std::string_view base,
               int64_t count,
               std::initializer_list<std::string_view> args) {
  std::string key(base);
  key += PluralFor(Language(), count) == PluralForm::kOne ? ".one" : ".other";
  return Format(T(key), args);
}

std::string_view Language() {
  return Catalogs()[g_language.load(std::memory_order_relaxed)].language;
}

void SetLanguage(std::string_view tag) {
  const std::span<const Catalog> catalogs = Catalogs();
  size_t index = 0;
  for (size_t i = 0; i < catalogs.size(); ++i) {
    if (catalogs[i].language == tag) {
      index = i;
    }
  }
  g_language.store(index, std::memory_order_relaxed);
}

std::string Format(std::string_view text,
                   std::initializer_list<std::string_view> args) {
  std::string out;
  out.reserve(text.size());
  size_t at = 0;
  while (at < text.size()) {
    const size_t open = text.find('{', at);
    if (open == std::string_view::npos) {
      break;
    }
    // A position: one or more ASCII digits, then '}'.
    size_t end = open + 1;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9') {
      ++end;
    }
    if (end == open + 1 || end == text.size() || text[end] != '}') {
      out.append(text.substr(at, open + 1 - at));
      at = open + 1;
      continue;
    }
    out.append(text.substr(at, open - at));
    // More digits than any argument count can need: no argument.
    const std::string_view digits = text.substr(open + 1, end - open - 1);
    if (digits.size() <= 9) {
      size_t position = 0;
      for (const char digit : digits) {
        position = position * 10 + static_cast<size_t>(digit - '0');
      }
      if (position < args.size()) {
        out.append(*(args.begin() + position));
      }
    }
    at = end + 1;
  }
  out.append(text.substr(at));
  return out;
}

PluralForm PluralFor(std::string_view language, int64_t count) {
  // One place per language's rule; English (and every language without its
  // own rule yet): "one" for exactly 1, as Intl.PluralRules("en") selects.
  return count == 1 ? PluralForm::kOne : PluralForm::kOther;
}

}  // namespace phi_client::i18n
