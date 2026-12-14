// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The read model of datacore/: each family's view
// built from its snapshot (datacore/model/*_view.h), and the ReadModel's
// rounds over a scripted submit function. The contract is the data core's
// phi_host.proto (DC = the lock's source, include/phi_host.proto: Snapshot,
// PinsSnapshot, BookmarksSnapshot, RulesSnapshot, SpacesSnapshot, Changed)
// and the reference host's cache rules (DC bindings/swift/Sources/
// PhiDataCore/AccountSession.swift:38-57, 1795-1807, 1905-1913). Mac has
// not mounted the data core: no Mac behaviour is claimed here.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/model/bookmarks_view.h"
#include "datacore/model/owner.h"
#include "datacore/model/pins_view.h"
#include "datacore/model/profiles_view.h"
#include "datacore/model/read_model.h"
#include "datacore/model/rules_view.h"
#include "datacore/model/settings_view.h"
#include "datacore/model/spaces_view.h"
#include "gtest/gtest.h"

namespace phi_datacore::model {
namespace {

// --- Builders of snapshot rows ---

host_v1::SpaceRef DefaultRef() {
  host_v1::SpaceRef ref;
  ref.kind.emplace<host_v1::SpaceRef::kDefaultSpace>();
  return ref;
}

host_v1::SpaceRef NamedRef(const std::string& space) {
  host_v1::SpaceRef ref;
  ref.kind.emplace<host_v1::SpaceRef::kSpace>(space);
  return ref;
}

host_v1::SpaceOwner SpaceOwnerOf(const std::string& profile,
                                 host_v1::SpaceRef ref) {
  host_v1::SpaceOwner owner;
  owner.profile = profile;
  owner.space = std::move(ref);
  return owner;
}

host_v1::PinOwner AppOwner() {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kApp>();
  return owner;
}

host_v1::PinOwner ProfileOwner(const std::string& profile) {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kProfile>(profile);
  return owner;
}

host_v1::PinOwner PinSpaceOwner(const std::string& profile,
                                host_v1::SpaceRef ref) {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kSpace>(
      SpaceOwnerOf(profile, std::move(ref)));
  return owner;
}

host_v1::PinRow Pin(const std::string& id, host_v1::PinOwner owner) {
  host_v1::PinRow row;
  row.id = id;
  row.owner = std::move(owner);
  row.title = "title " + id;
  row.url = "http://127.0.0.1/" + id;
  return row;
}

host_v1::BookmarkRow Root(const std::string& id, host_v1::SpaceOwner owner) {
  host_v1::BookmarkRow row;
  row.id = id;
  row.owner = std::move(owner);
  row.folder = true;
  row.title = "Bookmarks";
  return row;
}

host_v1::BookmarkRow Child(const std::string& id,
                           const std::string& parent,
                           host_v1::SpaceOwner owner,
                           bool folder = false) {
  host_v1::BookmarkRow row;
  row.id = id;
  row.parent = parent;
  row.owner = std::move(owner);
  row.folder = folder;
  row.title = "title " + id;
  row.url = folder ? "placeholder" : "http://127.0.0.1/" + id;
  return row;
}

std::vector<std::string> Ids(const std::vector<PinView>& pins) {
  std::vector<std::string> ids;
  ids.reserve(pins.size());
  for (const PinView& pin : pins) {
    ids.push_back(pin.id);
  }
  return ids;
}

std::vector<std::string> Ids(const std::vector<BookmarkView>& nodes) {
  std::vector<std::string> ids;
  ids.reserve(nodes.size());
  for (const BookmarkView& node : nodes) {
    ids.push_back(node.id);
  }
  return ids;
}

// --- Owners ---

TEST(DatacoreOwnerTest, EachPinOwnerKindIsItsOwnKey) {
  EXPECT_EQ(OwnerKey::App(), OwnerOf(AppOwner()));
  EXPECT_EQ(OwnerKey::Profile("p"), OwnerOf(ProfileOwner("p")));
  EXPECT_EQ(OwnerKey::DefaultSpace("p"),
            OwnerOf(PinSpaceOwner("p", DefaultRef())));
  EXPECT_EQ(OwnerKey::Space("p", "s"),
            OwnerOf(PinSpaceOwner("p", NamedRef("s"))));
  // The default tree and a Space that happens to be named like it differ.
  EXPECT_NE(OwnerKey::DefaultSpace("p"), OwnerKey::Space("p", ""));
  EXPECT_NE(OwnerKey::Profile("p"), OwnerKey::Profile("q"));
}

// The way back: a write names its owner in the
// core's terms (phi_host.proto PinOwner, SpaceOwner, SpaceRef); each key
// gives the owner it was read from.
TEST(DatacoreOwnerTest, EachKeyNamesTheOwnerItWasReadFrom) {
  EXPECT_EQ(AppOwner(), PinOwnerOf(OwnerKey::App()));
  EXPECT_EQ(ProfileOwner("p"), PinOwnerOf(OwnerKey::Profile("p")));
  EXPECT_EQ(PinSpaceOwner("p", DefaultRef()),
            PinOwnerOf(OwnerKey::DefaultSpace("p")));
  EXPECT_EQ(PinSpaceOwner("p", NamedRef("s")),
            PinOwnerOf(OwnerKey::Space("p", "s")));
  EXPECT_EQ(SpaceOwnerOf("p", DefaultRef()),
            SpaceOwnerFor(OwnerKey::DefaultSpace("p")));
  EXPECT_EQ(SpaceOwnerOf("p", NamedRef("s")),
            SpaceOwnerFor(OwnerKey::Space("p", "s")));
  // A key that is no Space names no SpaceRef.
  host_v1::SpaceOwner no_space;
  no_space.profile = "p";
  EXPECT_EQ(no_space, SpaceOwnerFor(OwnerKey::Profile("p")));
  EXPECT_EQ(host_v1::SpaceOwner(), SpaceOwnerFor(OwnerKey::App()));
}

TEST(DatacoreOwnerTest, AnOwnerThatNamesNothingIsNone) {
  EXPECT_EQ(std::nullopt, OwnerOf(host_v1::PinOwner{}));
  host_v1::SpaceOwner no_ref;
  no_ref.profile = "p";
  EXPECT_EQ(std::nullopt, OwnerOf(no_ref));
}

// --- SPACES ---

TEST(DatacoreSpacesViewTest, TheStripKeepsTheCoresOrderAndDefault) {
  // SpacesSnapshot: "The visible strip of persistent Spaces in its order".
  host_v1::SpacesSnapshot snapshot;
  for (const char* id : {"b", "a", "c"}) {
    host_v1::SpaceRow row;
    row.id = id;
    row.profile = "Default";
    row.name = std::string("name ") + id;
    row.color_hex = "#3A6FF8";
    row.icon_name = "phi:phi-icon-view-grid-add";
    row.profile_available = true;
    snapshot.spaces.push_back(row);
  }
  snapshot.default_space = "a";
  const SpacesView view = FromSnapshot(snapshot);
  ASSERT_EQ(3u, view.spaces.size());
  EXPECT_EQ("b", view.spaces[0].id);
  EXPECT_EQ("a", view.spaces[1].id);
  EXPECT_EQ("c", view.spaces[2].id);
  EXPECT_EQ("name a", view.spaces[1].name);
  EXPECT_EQ("Default", view.spaces[1].profile);
  EXPECT_EQ("#3A6FF8", view.spaces[1].color_hex);
  EXPECT_EQ("phi:phi-icon-view-grid-add", view.spaces[1].icon_name);
  EXPECT_TRUE(view.spaces[1].profile_available);
  EXPECT_EQ("a", view.default_space);
}

TEST(DatacoreSpacesViewTest, TheThemeComesFromTheAppearanceOrIsEmpty) {
  host_v1::SpacesSnapshot snapshot;
  host_v1::SpaceRow plain;
  plain.id = "plain";
  host_v1::SpaceRow no_theme;
  no_theme.id = "no-theme";
  no_theme.appearance.emplace().opacity_light = 0.5;
  host_v1::SpaceRow themed;
  themed.id = "themed";
  themed.appearance.emplace().theme = "aurora";
  snapshot.spaces = {plain, no_theme, themed};
  const SpacesView view = FromSnapshot(snapshot);
  ASSERT_EQ(3u, view.spaces.size());
  EXPECT_EQ("", view.spaces[0].theme);
  EXPECT_EQ("", view.spaces[1].theme);
  EXPECT_EQ("aurora", view.spaces[2].theme);
}

TEST(DatacoreSpacesViewTest, ASpaceOfAnUnavailableProfileIsListed) {
  // Choice: listed, as today.
  host_v1::SpacesSnapshot snapshot;
  host_v1::SpaceRow row;
  row.id = "s";
  row.profile_available = false;
  snapshot.spaces.push_back(row);
  const SpacesView view = FromSnapshot(snapshot);
  ASSERT_EQ(1u, view.spaces.size());
  EXPECT_FALSE(view.spaces[0].profile_available);
}

// --- PINS ---

TEST(DatacorePinsViewTest, PinsAreGroupedByOwnerInSnapshotOrder) {
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kSpace;
  snapshot.scope_generation = 4;
  snapshot.pins = {Pin("1", PinSpaceOwner("p", DefaultRef())),
                   Pin("2", PinSpaceOwner("p", NamedRef("s"))),
                   Pin("3", PinSpaceOwner("p", DefaultRef())),
                   Pin("4", PinSpaceOwner("q", DefaultRef()))};
  const PinsView view = FromSnapshot(snapshot);
  EXPECT_EQ(host_v1::PinScope::kSpace, view.scope);
  EXPECT_EQ(4, view.scope_generation);
  EXPECT_EQ(std::nullopt, view.pending);
  EXPECT_EQ((std::vector<std::string>{"1", "3"}),
            Ids(view.Of(OwnerKey::DefaultSpace("p"))));
  EXPECT_EQ((std::vector<std::string>{"2"}),
            Ids(view.Of(OwnerKey::Space("p", "s"))));
  EXPECT_EQ((std::vector<std::string>{"4"}),
            Ids(view.Of(OwnerKey::DefaultSpace("q"))));
  EXPECT_TRUE(view.Of(OwnerKey::Profile("p")).empty());
  EXPECT_EQ(0u, view.dropped);
}

TEST(DatacorePinsViewTest, TheColumnsAreCopiedAndAbsentOnesAreEmpty) {
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kApp;
  host_v1::PinRow full = Pin("full", AppOwner());
  full.icon = "phi:star";
  full.needs_metadata = true;
  full.image_primary = true;
  full.image_secondary = true;
  full.revision = 9;
  snapshot.pins = {full, Pin("bare", AppOwner())};
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::App());
  ASSERT_EQ(2u, pins.size());
  EXPECT_EQ("full", pins[0].id);
  EXPECT_EQ("title full", pins[0].title);
  EXPECT_EQ("http://127.0.0.1/full", pins[0].url);
  EXPECT_EQ("phi:star", pins[0].icon);
  EXPECT_TRUE(pins[0].needs_metadata);
  EXPECT_TRUE(pins[0].image_primary);
  EXPECT_TRUE(pins[0].image_secondary);
  EXPECT_EQ(9, pins[0].revision);
  EXPECT_EQ(OwnerKey::App(), pins[0].owner);
  EXPECT_EQ("", pins[1].icon);
  EXPECT_EQ("", pins[1].partner);
  EXPECT_EQ("", pins[1].layout);
}

TEST(DatacorePinsViewTest, APairsSecondPinFollowsTheFirst) {
  // The earlier row is the first of the pair (DC AccountSession.swift
  // pinToBookmark, gridUnit); its partner moves right after it.
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kProfile;
  host_v1::PinRow a = Pin("a", ProfileOwner("p"));
  a.partner = "c";
  a.layout = "vertical";
  host_v1::PinRow c = Pin("c", ProfileOwner("p"));
  c.partner = "a";
  c.layout = "vertical";
  snapshot.pins = {a, Pin("b", ProfileOwner("p")), c,
                   Pin("d", ProfileOwner("p"))};
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::Profile("p"));
  EXPECT_EQ((std::vector<std::string>{"a", "c", "b", "d"}), Ids(pins));
  ASSERT_EQ(4u, pins.size());
  EXPECT_EQ("c", pins[0].partner);
  EXPECT_EQ("vertical", pins[0].layout);
  EXPECT_EQ("a", pins[1].partner);
  EXPECT_EQ("vertical", pins[1].layout);
}

TEST(DatacorePinsViewTest, APartnerOfAnotherOwnerIsNoPartner) {
  // "The split partner, a Pin of the same owner" (PinRow.partner): a link
  // to anything else is dropped, with its layout, on both ends.
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kProfile;
  host_v1::PinRow a = Pin("a", ProfileOwner("p"));
  a.partner = "x";
  a.layout = "vertical";
  host_v1::PinRow x = Pin("x", ProfileOwner("q"));
  x.partner = "a";
  x.layout = "vertical";
  host_v1::PinRow b = Pin("b", ProfileOwner("p"));
  b.partner = "missing";
  b.layout = "horizontal";
  snapshot.pins = {a, x, b};
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& p = view.Of(OwnerKey::Profile("p"));
  ASSERT_EQ(2u, p.size());
  EXPECT_EQ("", p[0].partner);
  EXPECT_EQ("", p[0].layout);
  EXPECT_EQ("", p[1].partner);
  EXPECT_EQ("", p[1].layout);
  const std::vector<PinView>& q = view.Of(OwnerKey::Profile("q"));
  ASSERT_EQ(1u, q.size());
  EXPECT_EQ("", q[0].partner);
}

TEST(DatacorePinsViewTest, LinksThatDoNotPointBackAreNoPair) {
  // Choice (no dangling link): a pair is two Pins naming
  // each other; a one-sided link is dropped with its layout.
  host_v1::PinsSnapshot snapshot;
  host_v1::PinRow a = Pin("a", AppOwner());
  a.partner = "b";
  a.layout = "vertical";
  host_v1::PinRow b = Pin("b", AppOwner());
  b.partner = "c";
  b.layout = "vertical";
  snapshot.pins = {a, Pin("c", AppOwner()), b};
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::App());
  EXPECT_EQ((std::vector<std::string>{"a", "c", "b"}), Ids(pins));
  for (const PinView& pin : pins) {
    EXPECT_EQ("", pin.partner) << pin.id;
    EXPECT_EQ("", pin.layout) << pin.id;
  }
}

TEST(DatacorePinsViewTest, ASplitOfThreeKeepsItsPanesAndItsOrder) {
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kApp;
  std::vector<host_v1::PinRow> rows;
  for (const char* id : {"a", "b", "c"}) {
    host_v1::PinRow row = Pin(id, AppOwner());
    row.panes = {"c", "a", "b"};
    rows.push_back(row);
  }
  snapshot.pins = rows;
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::App());
  EXPECT_EQ((std::vector<std::string>{"a", "b", "c"}), Ids(pins));
  ASSERT_EQ(3u, pins.size());
  EXPECT_EQ((std::vector<std::string>{"c", "a", "b"}), pins[0].panes);
}

// The rows of a unit of three or four: each lists |panes| and has
// |layout|.
std::vector<host_v1::PinRow> UnitRows(const std::vector<std::string>& ids,
                                      const std::vector<std::string>& panes,
                                      const char* layout) {
  std::vector<host_v1::PinRow> rows;
  for (const std::string& id : ids) {
    host_v1::PinRow row = Pin(id.c_str(), AppOwner());
    row.panes = panes;
    row.layout = layout;
    rows.push_back(row);
  }
  return rows;
}

TEST(DatacorePinsViewTest, AUnitOfThreeOrFourFollowsItsFirstMember) {
  // DC AccountSession.swift gridUnit(of:): the members are the row's panes,
  // in the order of the rows (grid order); the unit stands at its first
  // member's place, as a pair does.
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kApp;
  const std::vector<host_v1::PinRow> three =
      UnitRows({"a", "b", "c"}, {"c", "a", "b"}, "horizontal");
  const std::vector<host_v1::PinRow> four =
      UnitRows({"m", "n", "o", "q"}, {"m", "n", "o", "q"}, "vertical");
  snapshot.pins = {three[0], Pin("x", AppOwner()), four[0],  three[1],
                   four[1],  Pin("y", AppOwner()), three[2], four[2],
                   four[3]};
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::App());
  EXPECT_EQ(
      (std::vector<std::string>{"a", "b", "c", "x", "m", "n", "o", "q", "y"}),
      Ids(pins));
  ASSERT_EQ(9u, pins.size());
  EXPECT_EQ((std::vector<std::string>{"c", "a", "b"}), pins[2].panes);
  EXPECT_EQ("horizontal", pins[2].layout);
  EXPECT_EQ((std::vector<std::string>{"m", "n", "o", "q"}), pins[7].panes);
  EXPECT_EQ("vertical", pins[7].layout);
}

TEST(DatacorePinsViewTest, AUnitThatIsNotWholeIsSinglePins) {
  // A member missing, of another owner, or listing other members: every row
  // of that list is a Pin alone (as a one-sided partner), in snapshot order.
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kApp;
  // c is missing.
  std::vector<host_v1::PinRow> rows =
      UnitRows({"a", "b"}, {"a", "b", "c"}, "vertical");
  // g lists other members than e and f do.
  for (host_v1::PinRow& row :
       UnitRows({"e", "f"}, {"e", "f", "g"}, "vertical")) {
    rows.insert(rows.begin() + 1, row);
  }
  host_v1::PinRow g = UnitRows({"g"}, {"e", "f", "g", "h"}, "vertical")[0];
  host_v1::PinRow h = UnitRows({"h"}, {"e", "f", "g", "h"}, "vertical")[0];
  // k's third member is of another owner.
  std::vector<host_v1::PinRow> k =
      UnitRows({"k", "l"}, {"k", "l", "z"}, "vertical");
  host_v1::PinRow z = UnitRows({"z"}, {"k", "l", "z"}, "vertical")[0];
  z.owner = ProfileOwner("p");
  rows.insert(rows.end(), {g, h, k[0], k[1], z});
  snapshot.pins = rows;
  const PinsView view = FromSnapshot(snapshot);
  const std::vector<PinView>& pins = view.Of(OwnerKey::App());
  EXPECT_EQ((std::vector<std::string>{"a", "f", "e", "b", "g", "h", "k", "l"}),
            Ids(pins));
  for (const PinView& pin : pins) {
    EXPECT_TRUE(pin.panes.empty()) << pin.id;
    EXPECT_EQ("", pin.layout) << pin.id;
  }
}

// The lookup a write needs: the row of an id
// under any owner, with its owner (WRONG_OWNER otherwise, phi_host.proto
// EditPin, DeletePin, SetPinSplit).
TEST(DatacorePinsViewTest, APinIsFoundWithItsOwner) {
  host_v1::PinsSnapshot snapshot;
  snapshot.scope = host_v1::PinScope::kSpace;
  snapshot.pins = {Pin("a", PinSpaceOwner("p", DefaultRef())),
                   Pin("b", PinSpaceOwner("p", NamedRef("s")))};
  const PinsView view = FromSnapshot(snapshot);
  const PinView* b = view.Find("b");
  ASSERT_NE(nullptr, b);
  EXPECT_EQ("http://127.0.0.1/b", b->url);
  EXPECT_EQ(OwnerKey::Space("p", "s"), b->owner);
  const PinView* a = view.Find("a");
  ASSERT_NE(nullptr, a);
  EXPECT_EQ(OwnerKey::DefaultSpace("p"), a->owner);
  EXPECT_EQ(nullptr, view.Find("nope"));
  EXPECT_EQ(nullptr, view.Find(""));
}

TEST(DatacorePinsViewTest, ARowWithoutOwnerIsDroppedAndCounted) {
  host_v1::PinsSnapshot snapshot;
  host_v1::PinRow orphan;
  orphan.id = "orphan";
  snapshot.pins = {orphan, Pin("a", AppOwner())};
  host_v1::PendingPinScope pending;
  pending.target = host_v1::PinScope::kSpace;
  pending.desired_revision = 3;
  snapshot.pending = pending;
  const PinsView view = FromSnapshot(snapshot);
  EXPECT_EQ(1u, view.dropped);
  EXPECT_EQ((std::vector<std::string>{"a"}), Ids(view.Of(OwnerKey::App())));
  ASSERT_TRUE(view.pending);
  EXPECT_EQ(host_v1::PinScope::kSpace,
            view.pending.value_or(host_v1::PendingPinScope()).target);
}

// --- BOOKMARKS ---

TEST(DatacoreBookmarksViewTest, ATreeIsReadInPreOrderWithoutItsRoot) {
  // The proto promises "parents before children and siblings in index
  // order" only: the view rebuilds a depth-first pre-order from the parent
  // links, so a snapshot listed breadth first comes out the same.
  const host_v1::SpaceOwner owner = SpaceOwnerOf("p", NamedRef("s"));
  host_v1::BookmarksSnapshot snapshot;
  snapshot.bookmarks = {
      Root("root", owner),        Child("f1", "root", owner, /*folder=*/true),
      Child("b1", "root", owner), Child("f2", "root", owner, /*folder=*/true),
      Child("b11", "f1", owner),  Child("f12", "f1", owner, /*folder=*/true),
      Child("b21", "f2", owner),  Child("b121", "f12", owner)};
  const BookmarksView view = FromSnapshot(snapshot);
  const OwnerKey key = OwnerKey::Space("p", "s");
  EXPECT_EQ(
      (std::vector<std::string>{"f1", "b11", "f12", "b121", "b1", "f2", "b21"}),
      Ids(view.Of(key)));
  ASSERT_EQ(1u, view.trees.count(key));
  EXPECT_EQ("root", view.trees.at(key).root);
  const std::vector<BookmarkView>& nodes = view.Of(key);
  EXPECT_EQ("", nodes[0].parent);  // A child of the root.
  EXPECT_EQ("f1", nodes[1].parent);
  EXPECT_EQ("f12", nodes[3].parent);
  EXPECT_EQ(0u, view.dropped);
}

TEST(DatacoreBookmarksViewTest, AFolderHasNoUrlAndAPageKeepsItsColumns) {
  const host_v1::SpaceOwner owner = SpaceOwnerOf("p", DefaultRef());
  host_v1::BookmarkRow page = Child("page", "root", owner);
  page.needs_metadata = true;
  page.image_primary = true;
  page.revision = 5;
  page.override_title = "ignored";
  host_v1::BookmarksSnapshot snapshot;
  snapshot.bookmarks = {Root("root", owner),
                        Child("folder", "root", owner, /*folder=*/true), page};
  const BookmarksView view = FromSnapshot(snapshot);
  const std::vector<BookmarkView>& nodes = view.Of(OwnerKey::DefaultSpace("p"));
  ASSERT_EQ(2u, nodes.size());
  EXPECT_TRUE(nodes[0].folder);
  EXPECT_EQ("", nodes[0].url);
  EXPECT_EQ("title folder", nodes[0].title);
  EXPECT_FALSE(nodes[1].folder);
  EXPECT_EQ("http://127.0.0.1/page", nodes[1].url);
  EXPECT_EQ("title page", nodes[1].title);
  EXPECT_TRUE(nodes[1].needs_metadata);
  EXPECT_TRUE(nodes[1].image_primary);
  EXPECT_EQ(5, nodes[1].revision);
  EXPECT_TRUE(nodes[1].panes.empty());
}

TEST(DatacoreBookmarksViewTest, ASplitBookmarkListsItsPanesInSlotOrder) {
  const host_v1::SpaceOwner owner = SpaceOwnerOf("p", DefaultRef());
  host_v1::BookmarkRow two = Child("two", "root", owner);
  two.secondary_url = "http://127.0.0.1/second";
  two.layout = "horizontal";
  host_v1::BookmarkRow four = Child("four", "root", owner);
  four.secondary_url = "http://127.0.0.1/2";
  four.secondary_title = "second";
  four.layout = "vertical";
  host_v1::ExtraPaneRow third;
  third.url = "http://127.0.0.1/3";
  third.title = "third";
  host_v1::ExtraPaneRow fourth;
  fourth.url = "http://127.0.0.1/4";
  four.extra_panes = {third, fourth};
  host_v1::BookmarksSnapshot snapshot;
  snapshot.bookmarks = {Root("root", owner), two, four};
  const BookmarksView view = FromSnapshot(snapshot);
  const std::vector<BookmarkView>& nodes = view.Of(OwnerKey::DefaultSpace("p"));
  ASSERT_EQ(2u, nodes.size());
  EXPECT_EQ((std::vector<PaneView>{{"http://127.0.0.1/second", ""}}),
            nodes[0].panes);
  EXPECT_EQ("horizontal", nodes[0].layout);
  EXPECT_EQ((std::vector<PaneView>{{"http://127.0.0.1/2", "second"},
                                   {"http://127.0.0.1/3", "third"},
                                   {"http://127.0.0.1/4", ""}}),
            nodes[1].panes);
  EXPECT_EQ("vertical", nodes[1].layout);
}

TEST(DatacoreBookmarksViewTest, ARowOutsideItsOwnersTreeIsDropped) {
  const host_v1::SpaceOwner p = SpaceOwnerOf("p", DefaultRef());
  const host_v1::SpaceOwner q = SpaceOwnerOf("q", DefaultRef());
  host_v1::BookmarkRow no_owner;
  no_owner.id = "no-owner";
  no_owner.parent = "root-p";
  host_v1::BookmarksSnapshot snapshot;
  snapshot.bookmarks = {Root("root-p", p), Child("lost", "nowhere", p),
                        Child("under-lost", "lost", p),
                        // A parent of another owner is not this tree's.
                        Child("cross", "root-q", p), no_owner,
                        Root("root-q", q), Child("kept", "root-q", q)};
  const BookmarksView view = FromSnapshot(snapshot);
  EXPECT_TRUE(view.Of(OwnerKey::DefaultSpace("p")).empty());
  EXPECT_EQ((std::vector<std::string>{"kept"}),
            Ids(view.Of(OwnerKey::DefaultSpace("q"))));
  EXPECT_EQ(4u, view.dropped);
}

// The lookup a write needs: a row's owner, for
// the command's owner (WRONG_OWNER otherwise, phi_host.proto RenameBookmark,
// MoveBookmarks, DeleteBookmarks), and the row itself.
TEST(DatacoreBookmarksViewTest, ARowIsFoundWithItsOwner) {
  const host_v1::SpaceOwner p = SpaceOwnerOf("p", DefaultRef());
  const host_v1::SpaceOwner s = SpaceOwnerOf("p", NamedRef("s"));
  host_v1::BookmarksSnapshot snapshot;
  snapshot.bookmarks = {Root("root-p", p),
                        Child("folder", "root-p", p, /*folder=*/true),
                        Child("inner", "folder", p), Root("root-s", s),
                        Child("page", "root-s", s)};
  const BookmarksView view = FromSnapshot(snapshot);
  OwnerKey owner;
  const BookmarkView* inner = view.Find("inner", &owner);
  ASSERT_NE(nullptr, inner);
  EXPECT_EQ("folder", inner->parent);
  EXPECT_EQ(OwnerKey::DefaultSpace("p"), owner);
  const BookmarkView* page = view.Find("page", &owner);
  ASSERT_NE(nullptr, page);
  EXPECT_EQ("http://127.0.0.1/page", page->url);
  EXPECT_EQ(OwnerKey::Space("p", "s"), owner);
  const BookmarkView* folder = view.Find("folder", nullptr);
  ASSERT_NE(nullptr, folder);
  EXPECT_TRUE(folder->folder);
  // A root is not a row of its tree; an unknown id is none.
  EXPECT_EQ(nullptr, view.Find("root-p", &owner));
  EXPECT_EQ(nullptr, view.Find("nope", &owner));
}

TEST(DatacoreBookmarksViewTest, AnOwnerWithoutARootHasNoTree) {
  const BookmarksView view = FromSnapshot(host_v1::BookmarksSnapshot{});
  EXPECT_TRUE(view.Of(OwnerKey::DefaultSpace("p")).empty());
  EXPECT_TRUE(view.trees.empty());
}

// --- RULES ---

host_v1::RuleRow Rule(const std::string& id, host_v1::RuleTarget target) {
  host_v1::RuleRow row;
  row.id = id;
  row.host = id + ".test";
  row.target = std::move(target);
  return row;
}

template <size_t I>
host_v1::RuleTarget EmptyTarget() {
  host_v1::RuleTarget target;
  target.kind.emplace<I>();
  return target;
}

host_v1::RuleTarget SpaceTarget(const std::string& space) {
  host_v1::RuleTarget target;
  target.kind.emplace<host_v1::RuleTarget::kSpace>(space);
  return target;
}

TEST(DatacoreRulesViewTest, EachTargetKindAndTheIndexWithinItsGroup) {
  host_v1::RuleRow first = Rule("d1", EmptyTarget<1>());
  first.path_prefix = "/docs";
  first.ask = true;
  host_v1::RulesSnapshot snapshot;
  snapshot.rules = {first,
                    Rule("d2", EmptyTarget<1>()),
                    Rule("s1", SpaceTarget("s")),
                    Rule("t1", SpaceTarget("t")),
                    Rule("t2", SpaceTarget("t")),
                    Rule("k1", EmptyTarget<3>()),
                    Rule("i1", EmptyTarget<4>())};
  const RulesView view = FromSnapshot(snapshot);
  ASSERT_EQ(7u, view.rules.size());
  using Target = RuleView::Target;
  const std::vector<std::pair<Target, int64_t>> expected = {
      {Target::kDefaultSpace, 0}, {Target::kDefaultSpace, 1},
      {Target::kSpace, 0},        {Target::kSpace, 0},
      {Target::kSpace, 1},        {Target::kKiosk, 0},
      {Target::kIncognito, 0}};
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected[i].first, view.rules[i].target) << i;
    EXPECT_EQ(expected[i].second, view.rules[i].sort_order) << i;
  }
  EXPECT_EQ("s", view.rules[2].space);
  EXPECT_EQ("t", view.rules[4].space);
  EXPECT_EQ("d1", view.rules[0].id);
  EXPECT_EQ("d1.test", view.rules[0].host);
  EXPECT_EQ(std::optional<std::string>("/docs"), view.rules[0].path_prefix);
  EXPECT_TRUE(view.rules[0].ask);
  EXPECT_EQ(std::nullopt, view.rules[1].path_prefix);
  EXPECT_FALSE(view.rules[1].ask);
}

TEST(DatacoreRulesViewTest, ARuleWithoutATargetIsDropped) {
  host_v1::RuleRow no_target;
  no_target.id = "x";
  host_v1::RulesSnapshot snapshot;
  snapshot.rules = {no_target, Rule("k", EmptyTarget<3>()),
                    Rule("k2", EmptyTarget<3>())};
  const RulesView view = FromSnapshot(snapshot);
  ASSERT_EQ(2u, view.rules.size());
  EXPECT_EQ(1u, view.dropped);
  EXPECT_EQ(1, view.rules[1].sort_order);
}

// --- PROFILES and SETTINGS ---

TEST(DatacoreProfilesViewTest, TheRowsAreCopiedInOrder) {
  host_v1::ProfileRow a;
  a.id = "Default";
  a.display_name = "Person 1";
  a.available = true;
  host_v1::ProfileRow b;
  b.id = "Profile 1";
  b.device_only = true;
  host_v1::ProfilesSnapshot snapshot;
  snapshot.profiles = {a, b};
  const ProfilesView view = FromSnapshot(snapshot);
  EXPECT_EQ(
      (std::vector<ProfileView>{{"Default", "Person 1", true, false},
                                {"Profile 1", std::nullopt, false, true}}),
      view.profiles);
}

TEST(DatacoreSettingsViewTest, TheRowsAreCopiedInOrder) {
  host_v1::SettingRow layout;
  layout.key = host_v1::SettingKey::kLayoutMode;
  layout.value.emplace<host_v1::SettingRow::kText>("balanced");
  host_v1::SettingRow unknown;
  unknown.key = host_v1::SettingKey::kAlwaysShowUrlPath;
  host_v1::SettingsSnapshot snapshot;
  snapshot.settings = {layout, unknown};
  const SettingsView view = FromSnapshot(snapshot);
  ASSERT_EQ(2u, view.settings.size());
  EXPECT_EQ(host_v1::SettingKey::kLayoutMode, view.settings[0].key);
  EXPECT_EQ(std::string("balanced"),
            std::get<std::string>(view.settings[0].value));
  EXPECT_EQ(host_v1::SettingKey::kAlwaysShowUrlPath, view.settings[1].key);
  EXPECT_TRUE(std::holds_alternative<std::monostate>(view.settings[1].value));
}

// --- ReadModel ---

using Family = host_v1::Family;
constexpr char kStore[] = "store-1";

// The mount's Submit, scripted: it records each read's family and answers
// with |next_status| (accepted with tickets from 100 by default).
struct ScriptedCore {
  std::vector<Family> reads;
  std::vector<uint64_t> tickets;
  ReadModel::SubmitStatus next_status = ReadModel::SubmitStatus::kAccepted;
  uint64_t next_ticket = 100;
  // >= 0: that many more reads are accepted, then every one is BUSY.
  int accepted_left = -1;
  std::vector<std::string> log;

  ReadModel::Submitted Submit(const host_v1::Submission& submission) {
    const host_v1::ReadSnapshot* read =
        std::get_if<host_v1::Submission::kRead>(&submission.work);
    EXPECT_NE(nullptr, read);
    if (accepted_left == 0) {
      return {ReadModel::SubmitStatus::kBusy, 0};
    }
    if (next_status != ReadModel::SubmitStatus::kAccepted) {
      return {next_status, 0};
    }
    if (accepted_left > 0) {
      --accepted_left;
    }
    reads.push_back(read ? read->family : Family::kUnspecified);
    tickets.push_back(next_ticket);
    return {ReadModel::SubmitStatus::kAccepted, next_ticket++};
  }
};

std::unique_ptr<ReadModel> MakeModel(ScriptedCore& core) {
  return std::make_unique<ReadModel>(
      kStore,
      [&core](const host_v1::Submission& submission) {
        return core.Submit(submission);
      },
      [&core](const std::string& line) { core.log.push_back(line); });
}

// A snapshot of |family| with |marker| in a field its view keeps, so two
// snapshots with different markers make different views.
host_v1::Snapshot SnapshotOf(Family family,
                             const std::string& marker = "",
                             int64_t revision = 1,
                             const std::string& store = kStore) {
  host_v1::Snapshot snapshot;
  snapshot.store = store;
  snapshot.revision = revision;
  switch (family) {
    case Family::kProfiles: {
      host_v1::ProfilesSnapshot profiles;
      profiles.profiles.emplace_back().id = marker;
      snapshot.content = profiles;
      break;
    }
    case Family::kSpaces: {
      host_v1::SpacesSnapshot spaces;
      spaces.default_space = marker;
      snapshot.content = spaces;
      break;
    }
    case Family::kPins: {
      host_v1::PinsSnapshot pins;
      pins.scope_generation = static_cast<int64_t>(marker.size());
      snapshot.content = pins;
      break;
    }
    case Family::kBookmarks: {
      host_v1::BookmarksSnapshot bookmarks;
      bookmarks.bookmarks.push_back(
          Root("root" + marker, SpaceOwnerOf("p", DefaultRef())));
      snapshot.content = bookmarks;
      break;
    }
    case Family::kRules: {
      host_v1::RulesSnapshot rules;
      rules.rules.push_back(Rule(marker, EmptyTarget<1>()));
      snapshot.content = rules;
      break;
    }
    case Family::kSettings: {
      host_v1::SettingsSnapshot settings;
      settings.settings.emplace_back().value = marker;
      snapshot.content = settings;
      break;
    }
    default:
      break;
  }
  return snapshot;
}

host_v1::Completed Answer(uint64_t ticket, host_v1::Snapshot snapshot) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kSnapshot>(std::move(snapshot));
  return completed;
}

template <size_t I>
host_v1::Completed Failure(uint64_t ticket) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<I>();
  return completed;
}

host_v1::Changed ChangedOf(const std::vector<Family>& families,
                           int64_t revision = 2) {
  host_v1::Changed changed;
  changed.revision = revision;
  for (const Family family : families) {
    changed.families.push_back({family});
  }
  return changed;
}

// Answers every read in flight from |from| on (in order) with a snapshot
// carrying |marker|.
void AnswerAll(ReadModel& model,
               ScriptedCore& core,
               size_t from,
               const std::string& marker = "",
               int64_t revision = 1) {
  const size_t end = core.reads.size();
  for (size_t i = from; i < end; ++i) {
    EXPECT_TRUE(model.OnCompleted(
        Answer(core.tickets[i], SnapshotOf(core.reads[i], marker, revision))));
  }
}

const std::vector<Family> kAll = {Family::kProfiles, Family::kSpaces,
                                  Family::kPins,     Family::kBookmarks,
                                  Family::kRules,    Family::kSettings};

TEST(DatacoreReadModelTest, BeginReadsEveryFamilyInFamilyOrder) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->Begin();
  EXPECT_EQ(kAll, core.reads);
  EXPECT_FALSE(model->loaded());
}

TEST(DatacoreReadModelTest, TheFirstLoadIsInstalledAtOnceWithoutAListener) {
  ScriptedCore core;
  auto model = MakeModel(core);
  int calls = 0;
  model->SetListener([&](const Families&) { ++calls; });
  model->Begin();
  for (size_t i = 0; i + 1 < kAll.size(); ++i) {
    ASSERT_TRUE(model->OnCompleted(
        Answer(core.tickets[i], SnapshotOf(core.reads[i], "x"))));
  }
  // Five of six answered: nothing is installed yet.
  EXPECT_EQ(nullptr, model->profiles());
  EXPECT_EQ(nullptr, model->spaces());
  EXPECT_FALSE(model->loaded());
  ASSERT_TRUE(model->OnCompleted(
      Answer(core.tickets[5], SnapshotOf(core.reads[5], "x"))));
  EXPECT_TRUE(model->loaded());
  EXPECT_FALSE(model->failed());
  ASSERT_NE(nullptr, model->spaces());
  EXPECT_EQ("x", model->spaces()->default_space);
  EXPECT_NE(nullptr, model->profiles());
  EXPECT_NE(nullptr, model->pins());
  EXPECT_NE(nullptr, model->bookmarks());
  EXPECT_NE(nullptr, model->rules());
  EXPECT_NE(nullptr, model->settings());
  EXPECT_EQ(0, calls);
  EXPECT_EQ(kAll.size(), core.reads.size());  // No second round.
}

// A model whose first load is done.
std::unique_ptr<ReadModel> LoadedModel(ScriptedCore& core) {
  auto model = MakeModel(core);
  model->Begin();
  AnswerAll(*model, core, 0);
  EXPECT_TRUE(model->loaded());
  return model;
}

TEST(DatacoreReadModelTest, AChangeReadsTheNamedFamiliesAndTellsWhatDiffers) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  std::vector<Families> told;
  model->SetListener([&](const Families& changed) { told.push_back(changed); });
  model->OnChanged(ChangedOf({Family::kPins, Family::kSpaces}));
  ASSERT_EQ(8u, core.reads.size());
  EXPECT_EQ(Family::kSpaces, core.reads[6]);  // Family order.
  EXPECT_EQ(Family::kPins, core.reads[7]);
  // The SPACES view differs, the PINS view is the same.
  EXPECT_TRUE(model->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "new", 2))));
  EXPECT_TRUE(told.empty());
  EXPECT_TRUE(model->OnCompleted(
      Answer(core.tickets[7], SnapshotOf(Family::kPins, "", 2))));
  Families spaces;
  spaces.Add(Family::kSpaces);
  EXPECT_EQ(std::vector<Families>{spaces}, told);
  EXPECT_EQ("new", model->spaces()->default_space);
  EXPECT_EQ(2, model->revision());
}

TEST(DatacoreReadModelTest, AChangeThatChangedNothingTellsNothing) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  int calls = 0;
  model->SetListener([&](const Families&) { ++calls; });
  model->OnChanged(ChangedOf({Family::kRules}));
  AnswerAll(*model, core, 6);
  EXPECT_EQ(0, calls);
}

TEST(DatacoreReadModelTest, ChangesDuringARoundCostOneMoreRound) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({Family::kSpaces}));
  ASSERT_EQ(7u, core.reads.size());
  for (int i = 0; i < 10; ++i) {
    model->OnChanged(ChangedOf({Family::kSpaces, Family::kRules}));
  }
  EXPECT_EQ(7u, core.reads.size());  // Nothing while the round runs.
  AnswerAll(*model, core, 6, "a", 2);
  // One more round: SPACES and RULES once each.
  EXPECT_EQ((std::vector<Family>{Family::kSpaces, Family::kRules}),
            std::vector<Family>(core.reads.begin() + 7, core.reads.end()));
  AnswerAll(*model, core, 7, "b", 3);
  EXPECT_EQ(9u, core.reads.size());
}

TEST(DatacoreReadModelTest, AChangeWithoutFamiliesOnlyRecordsItsRevision) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({}, 7));
  EXPECT_EQ(6u, core.reads.size());
  EXPECT_EQ(7, model->revision());
}

TEST(DatacoreReadModelTest, ATicketThatIsNotTheModelsIsNotTaken) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  EXPECT_FALSE(model->OnCompleted(Answer(5, SnapshotOf(Family::kSpaces, "z"))));
  EXPECT_EQ("", model->spaces()->default_space);
}

TEST(DatacoreReadModelTest, ASnapshotOfAnotherStoreIsNotTaken) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_TRUE(model->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "z", 2, "other"))));
  EXPECT_EQ("", model->spaces()->default_space);
  EXPECT_TRUE(model->stale(Family::kSpaces));
  EXPECT_FALSE(core.log.empty());
}

TEST(DatacoreReadModelTest, AnOlderSnapshotIsNotTaken) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->Begin();
  AnswerAll(*model, core, 0, "", 5);
  model->OnChanged(ChangedOf({Family::kSpaces}, 6));
  EXPECT_TRUE(model->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "old", 4))));
  EXPECT_EQ("", model->spaces()->default_space);
  EXPECT_TRUE(model->stale(Family::kSpaces));
}

TEST(DatacoreReadModelTest, AFailedReadKeepsTheViewAndIsNotRetried) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  const std::shared_ptr<const SpacesView> before = model->spaces();
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_TRUE(model->OnCompleted(
      Failure<host_v1::Completed::kFailed>(core.tickets[6])));
  EXPECT_EQ(before, model->spaces());
  EXPECT_TRUE(model->stale(Family::kSpaces));
  EXPECT_FALSE(model->failed());
  EXPECT_EQ(7u, core.reads.size());  // Not read again by itself.
  EXPECT_EQ(1u, core.log.size());
  // The next change naming it reads it again, and a view clears the mark.
  model->OnChanged(ChangedOf({Family::kSpaces}, 3));
  ASSERT_EQ(8u, core.reads.size());
  AnswerAll(*model, core, 7, "back", 3);
  EXPECT_FALSE(model->stale(Family::kSpaces));
  EXPECT_EQ("back", model->spaces()->default_space);
}

TEST(DatacoreReadModelTest, EveryKindOfFailedAnswerIsAFailedRead) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf(
      {Family::kProfiles, Family::kSpaces, Family::kPins, Family::kBookmarks}));
  ASSERT_EQ(10u, core.reads.size());
  model->OnCompleted(Failure<host_v1::Completed::kCancelled>(core.tickets[6]));
  model->OnCompleted(
      Failure<host_v1::Completed::kInterrupted>(core.tickets[7]));
  model->OnCompleted(Failure<host_v1::Completed::kRetired>(core.tickets[8]));
  // An answer that is no snapshot at all.
  model->OnCompleted(Failure<host_v1::Completed::kOutcome>(core.tickets[9]));
  for (const Family family : {Family::kProfiles, Family::kSpaces, Family::kPins,
                              Family::kBookmarks}) {
    EXPECT_TRUE(model->stale(family)) << FamilyName(family);
  }
  EXPECT_FALSE(model->stale(Family::kRules));
}

TEST(DatacoreReadModelTest, AFailedFirstReadFailsTheFirstLoad) {
  // Choice: a failed first read takes
  // the "store did not open" path; the model says so.
  ScriptedCore core;
  auto model = MakeModel(core);
  model->Begin();
  model->OnCompleted(Failure<host_v1::Completed::kFailed>(core.tickets[0]));
  AnswerAll(*model, core, 1);
  EXPECT_TRUE(model->failed());
  EXPECT_FALSE(model->loaded());
}

TEST(DatacoreReadModelTest, ABusyMailboxIsTriedAgainOnTheNextCompleted) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  core.next_status = ReadModel::SubmitStatus::kBusy;
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_EQ(6u, core.reads.size());
  EXPECT_FALSE(model->failed());
  core.next_status = ReadModel::SubmitStatus::kAccepted;
  // Another reader's Completed frees the mailbox.
  EXPECT_FALSE(model->OnCompleted(Answer(5, SnapshotOf(Family::kPins))));
  ASSERT_EQ(7u, core.reads.size());
  EXPECT_EQ(Family::kSpaces, core.reads[6]);
}

TEST(DatacoreReadModelTest, ARefusedSubmitFailsTheModel) {
  ScriptedCore core;
  auto model = MakeModel(core);
  core.next_status = ReadModel::SubmitStatus::kRefused;
  model->Begin();
  EXPECT_TRUE(model->failed());
  EXPECT_FALSE(model->loaded());
}

TEST(DatacoreReadModelTest, ARoundThatEndsInsideTheListenerIsToldAfterIt) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  std::vector<Families> told;
  int depth = 0;
  int deepest = 0;
  model->SetListener([&](const Families& changed) {
    ++depth;
    deepest = std::max(deepest, depth);
    told.push_back(changed);
    if (told.size() == 1) {
      // The host drains the next change and its answer from in here.
      model->OnChanged(ChangedOf({Family::kRules}, 3));
      AnswerAll(*model, core, 7, "r", 3);
      EXPECT_EQ(1u, told.size());  // Not yet: this call has not returned.
    }
    --depth;
  });
  model->OnChanged(ChangedOf({Family::kSpaces}));
  AnswerAll(*model, core, 6, "s", 2);
  Families spaces;
  spaces.Add(Family::kSpaces);
  Families rules;
  rules.Add(Family::kRules);
  EXPECT_EQ((std::vector<Families>{spaces, rules}), told);
  EXPECT_EQ(1, deepest);
}

// The listener may destroy the model (its owner goes, an account switch the
// notice led to): after the call the model touches nothing of itself, also
// with more queued for the next round (--sanitize: no use after free).
TEST(DatacoreReadModelTest, AListenerMayDestroyTheModel) {
  ScriptedCore core;
  std::unique_ptr<ReadModel> model = LoadedModel(core);
  int calls = 0;
  model->SetListener([&](const Families&) {
    ++calls;
    model.reset();
  });
  // The first load took reads 0-5; the SPACES read is read 6.
  model->OnChanged(ChangedOf({Family::kSpaces}));
  ReadModel* const raw = model.get();
  // A change during the round: the next round would be kicked.
  raw->OnChanged(ChangedOf({Family::kRules}, 3));
  EXPECT_TRUE(raw->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "new", 2))));
  EXPECT_EQ(nullptr, model);
  EXPECT_EQ(1, calls);
  // No RULES read (it would be read 7): nothing was read after the call.
  EXPECT_EQ(7u, core.reads.size());
}

TEST(DatacoreReadModelTest, AReaderKeepsItsViewAcrossALaterRound) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  const std::shared_ptr<const SpacesView> held = model->spaces();
  model->OnChanged(ChangedOf({Family::kSpaces}));
  AnswerAll(*model, core, 6, "later", 2);
  EXPECT_EQ("", held->default_space);
  EXPECT_EQ("later", model->spaces()->default_space);
}

TEST(DatacoreReadModelTest, AStoppedModelReadsNothingAndKeepsItsViews) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->Stop();
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_EQ(6u, core.reads.size());
  EXPECT_NE(nullptr, model->spaces());
}

TEST(DatacoreReadModelTest, NothingIsReadBeforeBegin) {
  ScriptedCore core;
  auto model = MakeModel(core);
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_TRUE(core.reads.empty());
  model->Begin();
  EXPECT_EQ(kAll, core.reads);
}

TEST(DatacoreReadModelTest, ABusyMailboxInARoundHoldsTheRoundsInstall) {
  // Choice: a round's views are installed
  // together, also when the mailbox was full for some of its reads.
  ScriptedCore core;
  auto model = MakeModel(core);
  core.accepted_left = 2;
  model->Begin();
  ASSERT_EQ(2u, core.reads.size());
  AnswerAll(*model, core, 0, "x");
  // The two answers freed the mailbox only for the core: the rest is
  // tried on each Completed; nothing is installed meanwhile.
  EXPECT_EQ(nullptr, model->profiles());
  core.accepted_left = -1;
  EXPECT_FALSE(model->OnCompleted(Answer(5, SnapshotOf(Family::kPins))));
  ASSERT_EQ(6u, core.reads.size());
  EXPECT_EQ(nullptr, model->profiles());
  AnswerAll(*model, core, 2, "x");
  EXPECT_TRUE(model->loaded());
  EXPECT_EQ("x", model->spaces()->default_space);
}

TEST(DatacoreReadModelTest, AReadThatEndsAfterStopIsNotInstalled) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  int calls = 0;
  model->SetListener([&](const Families&) { ++calls; });
  model->OnChanged(ChangedOf({Family::kSpaces}));
  model->Stop();
  EXPECT_TRUE(model->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "late", 2))));
  EXPECT_EQ("", model->spaces()->default_space);
  EXPECT_EQ(0, calls);
}

// --- Pending: a write waits until the families
// its command can change have no read left: marked by a Changed, in flight,
// or answered while the rest of the round is not. ---

Families Of(std::initializer_list<Family> families) {
  Families set;
  for (const Family family : families) {
    set.Add(family);
  }
  return set;
}

TEST(DatacoreReadModelTest, ALoadedModelHasNothingPending) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  EXPECT_FALSE(model->Pending(Families::All()));
}

TEST(DatacoreReadModelTest, AChangedFamilyIsPendingUntilItsViewIsInstalled) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({Family::kSpaces, Family::kPins}));
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
  EXPECT_FALSE(model->Pending(Of({Family::kRules})));
  // SPACES answered, PINS not: the round's views are not installed yet.
  ASSERT_TRUE(model->OnCompleted(
      Answer(core.tickets[6], SnapshotOf(Family::kSpaces, "new", 2))));
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
  ASSERT_TRUE(model->OnCompleted(
      Answer(core.tickets[7], SnapshotOf(Family::kPins, "", 2))));
  EXPECT_FALSE(model->Pending(Of({Family::kSpaces, Family::kPins})));
  EXPECT_EQ("new", model->spaces()->default_space);
}

TEST(DatacoreReadModelTest, AChangeDuringARoundIsPendingForTheNextRound) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({Family::kRules}));
  model->OnChanged(ChangedOf({Family::kSpaces}, 3));
  EXPECT_EQ(7u, core.reads.size());  // SPACES waits for the next round.
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
  AnswerAll(*model, core, 6, "a", 2);
  ASSERT_EQ(8u, core.reads.size());
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
  AnswerAll(*model, core, 7, "b", 3);
  EXPECT_FALSE(model->Pending(Of({Family::kSpaces})));
}

TEST(DatacoreReadModelTest, AReadWaitingOnABusyMailboxIsPending) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  core.next_status = ReadModel::SubmitStatus::kBusy;
  model->OnChanged(ChangedOf({Family::kSpaces}));
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
}

// A failed read, a failed model and a stopped one read nothing more: there
// is nothing to wait for (the write's wait would never end otherwise).
TEST(DatacoreReadModelTest, NothingIsPendingWhenNothingMoreIsRead) {
  ScriptedCore core;
  auto model = LoadedModel(core);
  model->OnChanged(ChangedOf({Family::kSpaces}));
  ASSERT_TRUE(model->OnCompleted(
      Failure<host_v1::Completed::kCancelled>(core.tickets[6])));
  EXPECT_FALSE(model->Pending(Of({Family::kSpaces})));

  model->OnChanged(ChangedOf({Family::kSpaces}, 3));
  EXPECT_TRUE(model->Pending(Of({Family::kSpaces})));
  model->Stop();
  EXPECT_FALSE(model->Pending(Of({Family::kSpaces})));

  ScriptedCore refusing;
  auto failed = LoadedModel(refusing);
  refusing.next_status = ReadModel::SubmitStatus::kRefused;
  failed->OnChanged(ChangedOf({Family::kSpaces}));
  ASSERT_TRUE(failed->failed());
  EXPECT_FALSE(failed->Pending(Of({Family::kSpaces})));
}

}  // namespace
}  // namespace phi_datacore::model
