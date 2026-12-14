// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/stored_url.h"

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Mac: the data-core branch sends a tab's URL as user_text and keeps what
// the core makes of it (DataCoreBookmarks.swift:203-207, :245-258). The
// expected texts are that rule worked by hand (DC
// crates/phi-core/src/url_input.rs parse :198-315, allowed :49-63) and the
// form the core accepted as serialized; the
// contract test checks them on the real core.

TEST(StoredUrlTest, ADataPageIsEncodedAsTheCoreStoresIt) {
  EXPECT_EQ("data:text/html,%3Ch1%3Ephi%3C/h1%3E",
            StoredUrlForm("data:text/html,<h1>phi</h1>"));
}

TEST(StoredUrlTest, AnAlreadyEncodedUrlIsKept) {
  for (const char* url :
       {"data:text/html,%3Cb%3Ex%3C/b%3E", "https://example.com/#a%20b",
        "file:///tmp/a%20b.html", "https://example.test/a?q=%E4%B8%AD"}) {
    EXPECT_EQ(url, StoredUrlForm(url));
  }
}

// The core's accepted list.
TEST(StoredUrlTest, AnOrdinaryUrlIsKept) {
  for (const char* url :
       {"https://example.com/", "http://127.0.0.1:8123/page?name=B",
        "chrome://newtab/", "about:blank",
        "https://u:p@host:8080/p;x?a=b&c=d#f", "javascript:void(0)",
        "http://[::1]:8080/x", "https://a.test/p?x=1:2@3/?4#f/?:@"}) {
    EXPECT_EQ(url, StoredUrlForm(url));
  }
}

// Chromium keeps these raw (url_canon_internal.h CHAR_QUERY,
// url_canon_etc.cc fragment, url_canon_path.cc); the core refuses them in a
// serialized URL (url_input.rs allowed :49-63).
TEST(StoredUrlTest, BytesChromiumKeepsRawAreEncodedPerComponent) {
  EXPECT_EQ("https://shop.example/list?filter%5Bcolor%5D=red",
            StoredUrlForm("https://shop.example/list?filter[color]=red"));
  EXPECT_EQ("https://x.test/p#a%7Cb", StoredUrlForm("https://x.test/p#a|b"));
  EXPECT_EQ("https://x.test/?q=100%25",
            StoredUrlForm("https://x.test/?q=100%"));
  EXPECT_EQ("https://x.test/a%5B1%5D", StoredUrlForm("https://x.test/a[1]"));
  EXPECT_EQ("https://x.test/a?b%5E#c", StoredUrlForm("https://x.test/a?b^#c"));
}

// Only the component that holds a refused byte is encoded.
TEST(StoredUrlTest, TheOtherComponentsAreLeftAsTheyAre) {
  EXPECT_EQ("https://x.test/a%20b?q=%5B#f",
            StoredUrlForm("https://x.test/a%20b?q=[#f"));
}

// url_input.rs:278-284: the first path segment's set has no ":".
TEST(StoredUrlTest, TheFirstPathSegmentEncodesAColon) {
  EXPECT_EQ("data:,a%3Ab%3C", StoredUrlForm("data:,a:b<"));
  EXPECT_EQ("data:,a%3C/b:c", StoredUrlForm("data:,a</b:c"));
}

// url_input.rs:96-103: Foundation encodes the whole invalid component,
// including existing %HH (as Mac).
TEST(StoredUrlTest, AComponentWithARefusedByteHasItsEscapesEncodedToo) {
  EXPECT_EQ("data:text/html,%3Cp%3E%2541%3C/p%3E",
            StoredUrlForm("data:text/html,<p>%41</p>"));
}

// url_input.rs:202-215: a bad scheme character makes parse refuse; the text
// is returned unchanged (a tab's URL never has one).
TEST(StoredUrlTest, ATextTheCoreRefusesIsReturnedUnchanged) {
  EXPECT_EQ("1a:<b>", StoredUrlForm("1a:<b>"));
  EXPECT_EQ("", StoredUrlForm(""));
}

TEST(StoredUrlTest, TheFormIsStable) {
  for (const char* url :
       {"data:text/html,<h1>phi</h1>", "https://shop.example/list?f[c]=r",
        "https://x.test/p#a|b", "https://x.test/?q=100%", "https://x.test/a[1]",
        "data:,a:b<", "data:text/html,<p>%41</p>", "https://example.com/"}) {
    const std::string once = StoredUrlForm(url);
    EXPECT_EQ(once, StoredUrlForm(once)) << url;
  }
}

}  // namespace
}  // namespace phi_client
