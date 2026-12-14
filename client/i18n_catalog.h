// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_I18N_CATALOG_H_
#define CLIENT_I18N_CATALOG_H_

#include <span>
#include <string_view>

// The client's text catalogs, built into the library: tools/gen-i18n-catalog.py
// writes the definitions below from i18n/<language>/client.json (rules in
// i18n/README.md). Static storage only; nothing is read or parsed at run time.
// Code reads texts through client/i18n.h, not through this file.

namespace phi_client::i18n {

struct CatalogEntry {
  std::string_view key;
  std::string_view text;  // UTF-8.
};

struct Catalog {
  std::string_view language;              // A BCP 47 tag, the directory's name.
  std::span<const CatalogEntry> entries;  // Sorted by key.
};

// Every language with a catalog, English ("en") first, then by tag.
std::span<const Catalog> Catalogs();

// The entries of |language|'s catalog; empty for a language without one.
std::span<const CatalogEntry> CatalogFor(std::string_view language);

}  // namespace phi_client::i18n

#endif  // CLIENT_I18N_CATALOG_H_
