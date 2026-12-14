// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/edited_url.h"

#include <optional>
#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Mac LocalStore.normalizedURL (LocalStore+Bookmark.swift:2478-2487), the
// rule of the editor's Save (Tab+Sidebar.swift:860-861).
struct Case {
  const char* typed;
  std::optional<std::string> stored;
};

TEST(EditedUrl, FollowsMacsNormalizedUrl) {
  const Case cases[] = {
      // With a scheme: as typed.
      {"http://127.0.0.1:8080/a?b=c#d", "http://127.0.0.1:8080/a?b=c#d"},
      {"https://example.com/", "https://example.com/"},
      {"phi://settings", "phi://settings"},
      {"file:///tmp/x.html", "file:///tmp/x.html"},
      // Without one: https:// in front.
      {"example.com", "https://example.com"},
      {"example.com/path?q=1", "https://example.com/path?q=1"},
      {"127.0.0.1/x", "https://127.0.0.1/x"},
      // Blank: nothing.
      {"", std::nullopt},
      {"   ", std::nullopt},
      {"\t\n", std::nullopt},
      // Not a URL: nothing.
      {"two words", std::nullopt},
      // Choice: Mac stores these two
      // percent-encoded.
      {"example.com/a b", std::nullopt},
      {"http://a\tb/", std::nullopt},
      // Surrounding blanks go first.
      {"  example.com  ", "https://example.com"},
      {"\n http://127.0.0.1/p \t", "http://127.0.0.1/p"},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(NormalizeEditedUrl(c.typed), c.stored) << "typed: " << c.typed;
  }
}

void ExpectStored(const Case& c) {
  EXPECT_EQ(NormalizeEditedUrl(c.typed), c.stored) << "typed: " << c.typed;
}

// Without a scheme, https:// goes in front only where the data core can
// read the result (Mac: url_input.rs legacy_mac_input :8-17, parse :202-271);
// else the core would put a second https:// in front of it. Mac refuses.
TEST(EditedUrl, AnAddressMacCannotReadIsRefused) {
  const Case cases[] = {
      // The host's characters.
      {"foo<bar>", std::nullopt},
      {"foo%zz", std::nullopt},
      {"user@foo<bar>/x", std::nullopt},
      // The port.
      {"127.0.0.1:abc", std::nullopt},
      {"1a:foo", std::nullopt},
      {"\xC3\xA9:foo", std::nullopt},
      // A bracketed literal.
      {"[::1]x", std::nullopt},
      {"[::1", std::nullopt},
      {"[<]", std::nullopt},
  };
  for (const Case& c : cases) {
    ExpectStored(c);
  }
}

// The scheme and the surrounding blanks are read as Mac reads them (Mac:
// url_input.rs :33-37, :202-223).
TEST(EditedUrl, TheSchemeAndTheTrimAreMacs) {
  const Case cases[] = {
      // An empty scheme is one.
      {":https://a.test/:", ":https://a.test/:"},
      // Foundation's whitespace beyond ASCII (url_input.rs:33-37).
      {"\xC2\x85https://a.test/\xC2\x85", "https://a.test/"},
      {"\xE2\x80\x8B"
       "a.test\xE3\x80\x80",
       "https://a.test"},
      {"\xC2\xA0\xE2\x80\x8B", std::nullopt},
  };
  for (const Case& c : cases) {
    ExpectStored(c);
  }
}

// Guards: what was stored before stays (Mac: url_input.rs parse :202-271).
TEST(EditedUrl, AReadableAddressIsKept) {
  const Case cases[] = {
      {"localhost", "https://localhost"},
      {"localhost:8080", "localhost:8080"},
      {"foo:bar", "foo:bar"},
      {"127.0.0.1:8080/x", "https://127.0.0.1:8080/x"},
      {"127.0.0.1:", "https://127.0.0.1:"},
      {"[::1]:8080/x", "https://[::1]:8080/x"},
      {"[fe80::1%en0]", "https://[fe80::1%en0]"},
      {"example.test.", "https://example.test."},
      {"a%41.example", "https://a%41.example"},
      {"user@example.test", "https://user@example.test"},
      {"a<b@example.test", "https://a<b@example.test"},
      {"example.test?q=<a>", "https://example.test?q=<a>"},
      {"//example.test/a", "https:////example.test/a"},
      // A host beyond ASCII is left to the core.
      {"b\xC3\xBC"
       "cher.example",
       "https://b\xC3\xBC"
       "cher.example"},
  };
  for (const Case& c : cases) {
    ExpectStored(c);
  }
}

TEST(EditedUrl, APhiPageGoesToTheFrameworkAsChrome) {
  EXPECT_EQ(ForFrameworkUrl("phi://settings/"), "chrome://settings/");
  EXPECT_EQ(ForFrameworkUrl("PHI://version"), "chrome://version");
  EXPECT_EQ(ForFrameworkUrl("https://phi.example/"), "https://phi.example/");
  EXPECT_EQ(ForFrameworkUrl("phi:"), "phi:");
}

}  // namespace
}  // namespace phi_client
