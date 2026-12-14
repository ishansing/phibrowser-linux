// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_I18N_H_
#define CLIENT_I18N_H_

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

// The texts the client puts on the screen, by key (i18n/README.md, "The
// client's texts"). The code names a key; the English text lives in
// i18n/en/client.json, built into the library (client/i18n_catalog.h). The
// rules are the page's (ui/src/shared/i18n/): positions {0}, {1}, ...; plural
// pairs <base>.one / <base>.other. Every function here may be called on any
// thread; the catalog's texts live in static storage for the life of the
// process.

namespace phi_client::i18n {

// The text of |key| in the current language. A key the language lacks gives
// the English text; a key English lacks gives |key| itself, a view of the
// caller's storage (visible in a screenshot, never a crash; Windows
// phi_i18n.cc PhiStr).
std::string_view T(std::string_view key);

// T(key) with each {n} replaced by args[n] (Format).
std::string Tf(std::string_view key,
               std::initializer_list<std::string_view> args);

// The <base>.one or <base>.other text by |count| and the current language's
// rule (PluralFor), with its {n} filled. The count is not inserted by itself:
// a text that shows it gets it as an argument.
std::string Tn(std::string_view base,
               int64_t count,
               std::initializer_list<std::string_view> args);

// The language the client shows, a BCP 47 tag with a catalog: "en" at start.
std::string_view Language();

// Sets the language the client shows; a tag without a catalog means English.
// The one entry a language setting will call.
void SetLanguage(std::string_view tag);

// |text| with each {n} (ASCII digits in braces) replaced by args[n]; a
// position without an argument becomes the empty string (as the page's
// format()); any other brace stays as it is.
std::string Format(std::string_view text,
                   std::initializer_list<std::string_view> args);

enum class PluralForm { kOne, kOther };

// The plural form |language| uses for |count|.
PluralForm PluralFor(std::string_view language, int64_t count);

}  // namespace phi_client::i18n

#endif  // CLIENT_I18N_H_
