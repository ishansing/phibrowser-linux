// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The host message codec of datacore/: the wire primitives
// (datacore/codec/wire.h) on hand-made bytes, against the data core's own
// codec (DC = the lock's source, crates/phi-runtime/src/host/wire.rs); and
// the generated codec (datacore/codec/host_v1.h, from DC's
// include/phi_host.proto) against DC's reference cases
// (compatibility/host/v1/: <case>.txt in protoc's text format, <case>.bin
// protoc's encoding of it), whose bytes the build compiles in as a table
// (host_v1_corpus.h). PHI_DATACORE_PROTO_SHA256 is the lock's digest of
// the schema (build-client.py).

#include "datacore/codec/wire.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/codec/host_v1_corpus.h"
#include "gtest/gtest.h"

namespace phi_datacore {
namespace {

using wire::DecodeError;
using wire::Field;

// The fields of |bytes| as the decoder hands them over (a message at depth
// 0 whose every field is taken).
struct Split {
  bool ok = false;
  DecodeError error = DecodeError::kTooLarge;
  std::vector<Field> fields;
};

bool Collect(void* message, const Field& field, int, DecodeError*) {
  static_cast<std::vector<Field>*>(message)->push_back(field);
  return true;
}

Split SplitFields(std::string_view bytes) {
  Split split;
  split.ok =
      wire::DecodeFields(bytes, 0, &Collect, &split.fields, &split.error);
  return split;
}

// One field of |bytes|, which must hold exactly one.
Field OnlyField(std::string_view bytes) {
  Split split = SplitFields(bytes);
  EXPECT_TRUE(split.ok);
  EXPECT_EQ(1u, split.fields.size());
  return split.fields.empty() ? Field() : split.fields[0];
}

std::string Bytes(std::initializer_list<uint8_t> list) {
  return std::string(list.begin(), list.end());
}

// The varint and the tag (wire.rs varint, decode_at).

TEST(DatacoreWireTest, AOneByteVarintIsRead) {
  const std::string bytes = Bytes({0x05});
  size_t position = 0;
  uint64_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadVarint(bytes, &position, &value, &error));
  EXPECT_EQ(5u, value);
  EXPECT_EQ(1u, position);
}

TEST(DatacoreWireTest, ATenByteVarintIsRead) {
  const std::string bytes =
      Bytes({0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01});
  size_t position = 0;
  uint64_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadVarint(bytes, &position, &value, &error));
  EXPECT_EQ(std::numeric_limits<uint64_t>::max(), value);
  EXPECT_EQ(10u, position);
}

TEST(DatacoreWireTest, AnElevenByteVarintIsRefused) {
  const std::string bytes =
      Bytes({0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x80, 0x00});
  size_t position = 0;
  uint64_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadVarint(bytes, &position, &value, &error));
  EXPECT_EQ(DecodeError::kVarintOverflow, error);
}

TEST(DatacoreWireTest, ATenthByteAboveOneIsRefused) {
  const std::string bytes =
      Bytes({0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02});
  size_t position = 0;
  uint64_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadVarint(bytes, &position, &value, &error));
  EXPECT_EQ(DecodeError::kVarintOverflow, error);
}

TEST(DatacoreWireTest, ACutVarintIsTruncated) {
  Split split = SplitFields(Bytes({0x08, 0x80}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kTruncated, split.error);
}

TEST(DatacoreWireTest, TagZeroIsRefused) {
  Split split = SplitFields(Bytes({0x00, 0x00}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kInvalidTag, split.error);
}

TEST(DatacoreWireTest, AFieldNumberAboveTheLimitIsRefused) {
  // Field 2^29 (0x20000000), wire type 0: tag 2^32 as a varint.
  Split split = SplitFields(Bytes({0x80, 0x80, 0x80, 0x80, 0x10, 0x00}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kInvalidTag, split.error);
  // The largest field number passes.
  EXPECT_TRUE(SplitFields(Bytes({0xf8, 0xff, 0xff, 0xff, 0x0f, 0x00})).ok);
}

TEST(DatacoreWireTest, WireTypesThreeToFiveAreWrongAndSixSevenInvalid) {
  for (uint8_t type : {3, 4, 5}) {
    Split split = SplitFields(Bytes({static_cast<uint8_t>(0x08 | type), 0}));
    EXPECT_FALSE(split.ok);
    EXPECT_EQ(DecodeError::kWrongWireType, split.error) << int{type};
  }
  for (uint8_t type : {6, 7}) {
    Split split = SplitFields(Bytes({static_cast<uint8_t>(0x08 | type), 0}));
    EXPECT_FALSE(split.ok);
    EXPECT_EQ(DecodeError::kInvalidTag, split.error) << int{type};
  }
}

TEST(DatacoreWireTest, ALengthPastTheEndIsTruncated) {
  Split split = SplitFields(Bytes({0x0a, 0x05, 'a'}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kTruncated, split.error);
  // A length that would wrap the position is truncated too.
  split = SplitFields(Bytes(
      {0x0a, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 'a'}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kTruncated, split.error);
}

TEST(DatacoreWireTest, ACutDoubleIsTruncated) {
  Split split = SplitFields(Bytes({0x09, 1, 2, 3, 4, 5, 6, 7}));
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(DecodeError::kTruncated, split.error);
}

TEST(DatacoreWireTest, FieldsArriveInWireOrderWithTheirPayloads) {
  // The fields point into the input: it outlives them.
  const std::string bytes = Bytes(
      {0x08, 0x96, 0x01, 0x12, 0x02, 'h', 'i', 0x19, 1, 2, 3, 4, 5, 6, 7, 8});
  Split split = SplitFields(bytes);
  ASSERT_TRUE(split.ok);
  ASSERT_EQ(3u, split.fields.size());
  EXPECT_EQ(1u, split.fields[0].number);
  EXPECT_EQ(Field::Payload::kVarint, split.fields[0].payload);
  EXPECT_EQ(150u, split.fields[0].integer);
  EXPECT_EQ(2u, split.fields[1].number);
  EXPECT_EQ(Field::Payload::kBytes, split.fields[1].payload);
  EXPECT_EQ("hi", split.fields[1].bytes);
  EXPECT_EQ(3u, split.fields[2].number);
  EXPECT_EQ(Field::Payload::kFixed64, split.fields[2].payload);
  EXPECT_EQ(0x0807060504030201u, split.fields[2].integer);
}

// Nesting: a message whose field 1 is again such a message.
bool Nest(void* message, const Field& field, int depth, DecodeError* error) {
  ++*static_cast<int*>(message);
  return wire::DecodeFields(field.bytes, depth + 1, &Nest, message, error);
}

std::string Nested(int levels) {
  std::string bytes;
  for (int i = 0; i < levels; ++i) {
    std::string outer;
    wire::PutDelimited(&outer, 1, bytes);
    bytes = outer;
  }
  return bytes;
}

TEST(DatacoreWireTest, DepthSixteenIsReadAndSeventeenRefused) {
  int count = 0;
  DecodeError error = DecodeError::kTooLarge;
  // Sixteen levels below the outermost message: the innermost is at 16.
  EXPECT_TRUE(wire::DecodeFields(Nested(16), 0, &Nest, &count, &error));
  EXPECT_EQ(16, count);
  EXPECT_FALSE(wire::DecodeFields(Nested(17), 0, &Nest, &count, &error));
  EXPECT_EQ(DecodeError::kDepth, error);
}

// The readers (wire.rs Field).

TEST(DatacoreWireTest, BoolIsZeroOrOne) {
  bool value = false;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadBool(OnlyField(Bytes({0x08, 0x01})), &value, &error));
  EXPECT_TRUE(value);
  EXPECT_FALSE(wire::ReadBool(OnlyField(Bytes({0x08, 0x02})), &value, &error));
  EXPECT_EQ(DecodeError::kInvalidValue, error);
}

TEST(DatacoreWireTest, Uint32OutOfRangeIsRefused) {
  uint32_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadU32(
      OnlyField(Bytes({0x08, 0xff, 0xff, 0xff, 0xff, 0x0f})), &value, &error));
  EXPECT_EQ(std::numeric_limits<uint32_t>::max(), value);
  // 2^32.
  EXPECT_FALSE(wire::ReadU32(
      OnlyField(Bytes({0x08, 0x80, 0x80, 0x80, 0x80, 0x10})), &value, &error));
  EXPECT_EQ(DecodeError::kInvalidValue, error);
}

TEST(DatacoreWireTest, AReaderRefusesAnotherWireType) {
  const Field bytes = OnlyField(Bytes({0x0a, 0x00}));
  const Field varint = OnlyField(Bytes({0x08, 0x00}));
  uint64_t number = 0;
  double real = 0;
  std::string text;
  DecodeError error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadU64(bytes, &number, &error));
  EXPECT_EQ(DecodeError::kWrongWireType, error);
  error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadDouble(varint, &real, &error));
  EXPECT_EQ(DecodeError::kWrongWireType, error);
  error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadString(varint, &text, &error));
  EXPECT_EQ(DecodeError::kWrongWireType, error);
}

TEST(DatacoreWireTest, NegativeInt64IsTenBytesAndReadsBack) {
  std::string out;
  wire::PutI64(&out, 1, -1);
  EXPECT_EQ(
      Bytes({0x08, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01}),
      out);
  int64_t value = 0;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadI64(OnlyField(out), &value, &error));
  EXPECT_EQ(-1, value);
}

TEST(DatacoreWireTest, NegativeZeroIsWrittenAndPositiveZeroOmitted) {
  std::string out;
  wire::PutDouble(&out, 1, 0.0);
  EXPECT_EQ("", out);
  wire::PutDouble(&out, 1, -0.0);
  EXPECT_EQ(Bytes({0x09, 0, 0, 0, 0, 0, 0, 0, 0x80}), out);
  double value = 1;
  DecodeError error = DecodeError::kTooLarge;
  ASSERT_TRUE(wire::ReadDouble(OnlyField(out), &value, &error));
  EXPECT_EQ(0.0, value);
  EXPECT_TRUE(std::signbit(value));
}

TEST(DatacoreWireTest, ImplicitWritersOmitTheDefaultAndAlwaysWritersDoNot) {
  std::string out;
  wire::PutBool(&out, 1, false);
  wire::PutU32(&out, 1, 0);
  wire::PutU64(&out, 1, 0);
  wire::PutI64(&out, 1, 0);
  wire::PutEnum(&out, 1, 0);
  wire::PutString(&out, 1, "");
  wire::PutBytes(&out, 1, "");
  wire::PutPackedU32(&out, 1, {});
  EXPECT_EQ("", out);
  wire::PutBoolAlways(&out, 1, false);
  wire::PutU32Always(&out, 2, 0);
  wire::PutU64Always(&out, 3, 0);
  wire::PutI64Always(&out, 4, 0);
  wire::PutEnumAlways(&out, 5, 0);
  wire::PutStringAlways(&out, 6, "");
  wire::PutBytesAlways(&out, 7, "");
  wire::PutDoubleAlways(&out, 8, 0.0);
  EXPECT_EQ(Bytes({0x08, 0, 0x10, 0, 0x18, 0, 0x20, 0, 0x28, 0, 0x32, 0,
                   0x3a, 0, 0x41, 0, 0,    0, 0,    0, 0,    0, 0}),
            out);
}

TEST(DatacoreWireTest, PackedUint32IsOneRecordAndReadsSeveral) {
  std::string out;
  wire::PutPackedU32(&out, 2, {1, 300});
  EXPECT_EQ(Bytes({0x12, 0x03, 0x01, 0xac, 0x02}), out);
  // Two records are their concatenation.
  out += Bytes({0x12, 0x01, 0x07});
  Split split = SplitFields(out);
  ASSERT_TRUE(split.ok);
  std::vector<uint32_t> values;
  DecodeError error = DecodeError::kTooLarge;
  for (const Field& field : split.fields) {
    ASSERT_TRUE(wire::ReadPackedU32(field, &values, &error));
  }
  EXPECT_EQ((std::vector<uint32_t>{1, 300, 7}), values);
}

TEST(DatacoreWireTest, PackedUint32RefusesTheUnpackedFormAndLargeValues) {
  std::vector<uint32_t> values;
  DecodeError error = DecodeError::kTooLarge;
  EXPECT_FALSE(
      wire::ReadPackedU32(OnlyField(Bytes({0x10, 0x01})), &values, &error));
  EXPECT_EQ(DecodeError::kWrongWireType, error);
  EXPECT_FALSE(wire::ReadPackedU32(
      OnlyField(Bytes({0x12, 0x05, 0x80, 0x80, 0x80, 0x80, 0x10})), &values,
      &error));
  EXPECT_EQ(DecodeError::kInvalidValue, error);
  EXPECT_FALSE(wire::ReadPackedU32(OnlyField(Bytes({0x12, 0x01, 0x80})),
                                   &values, &error));
  EXPECT_EQ(DecodeError::kTruncated, error);
}

// Strings: Rust's std::str::from_utf8.

TEST(DatacoreWireTest, StringsMustBeStrictUtf8) {
  const std::string_view valid[] = {"",
                                    "plain",
                                    "\xc3\xa9",
                                    "\xe2\x82\xac",
                                    "\xef\xbf\xbf",
                                    "\xf0\x9f\x98\x80",
                                    "\xf4\x8f\xbf\xbf",
                                    std::string_view("\0", 1)};
  for (std::string_view text : valid) {
    EXPECT_TRUE(wire::IsValidUtf8(text)) << text;
  }
  const std::string_view invalid[] = {
      "\x80",              // A continuation byte alone.
      "\xc0\x80",          // Overlong NUL.
      "\xc1\xbf",          // Overlong.
      "\xe0\x80\x80",      // Overlong three bytes.
      "\xe0\x9f\xbf",      // Overlong three bytes, the last one.
      "\xed\xa0\x80",      // Surrogate U+D800.
      "\xed\xbf\xbf",      // Surrogate U+DFFF.
      "\xf0\x8f\xbf\xbf",  // Overlong four bytes.
      "\xf4\x90\x80\x80",  // U+110000.
      "\xf5\x80\x80\x80",  // Lead byte above F4.
      "\xff",              // Never in UTF-8.
      "\xe2\x82",          // Cut.
      "a\xe2\x82",         // Cut at the end.
      "\xe2\x28\xa1",      // A bad continuation.
  };
  for (std::string_view text : invalid) {
    EXPECT_FALSE(wire::IsValidUtf8(text)) << testing::PrintToString(text);
  }
  std::string value;
  DecodeError error = DecodeError::kTooLarge;
  EXPECT_FALSE(wire::ReadString(OnlyField(Bytes({0x0a, 0x02, 0xc0, 0x80})),
                                &value, &error));
  EXPECT_EQ(DecodeError::kInvalidUtf8, error);
  // Bytes take anything.
  ASSERT_TRUE(wire::ReadBytes(OnlyField(Bytes({0x0a, 0x02, 0xc0, 0x80})),
                              &value, &error));
  EXPECT_EQ(Bytes({0xc0, 0x80}), value);
}

// The generated codec.

namespace host = host_v1;
namespace corpus = host_v1::corpus;

const corpus::Case* FindCase(std::string_view name) {
  for (size_t i = 0; i < corpus::kCaseCount; ++i) {
    if (corpus::kCases[i].name == name) {
      return &corpus::kCases[i];
    }
  }
  return nullptr;
}

// The case |name| decoded as |M|; a failure is reported and gives M().
template <class M>
M DecodeCase(std::string_view name) {
  const corpus::Case* found = FindCase(name);
  if (!found) {
    ADD_FAILURE() << "no case " << name;
    return M();
  }
  DecodeError why = DecodeError::kTooLarge;
  std::optional<M> message = host::Decode<M>(found->bytes, &why);
  if (!message) {
    ADD_FAILURE() << name << " does not decode: " << static_cast<int>(why);
    return M();
  }
  return *message;
}

// Decodes |bytes| as M and encodes the result into |written|.
using RoundTrip = bool (*)(std::string_view bytes,
                           std::string* written,
                           DecodeError* why);

template <class M>
bool RoundTripAs(std::string_view bytes,
                 std::string* written,
                 DecodeError* why) {
  std::optional<M> message = host::Decode<M>(bytes, why);
  if (!message) {
    return false;
  }
  *written = host::Encode(*message);
  return true;
}

// The message types the cases' '# message:' lines name: the ten roots.
constexpr std::pair<std::string_view, RoundTrip> kRoots[] = {
    {"CoreInfo", &RoundTripAs<host::CoreInfo>},
    {"OpenRequest", &RoundTripAs<host::OpenRequest>},
    {"Submission", &RoundTripAs<host::Submission>},
    {"EffectCompletion", &RoundTripAs<host::EffectCompletion>},
    {"Event", &RoundTripAs<host::Event>},
    {"PlannedIds", &RoundTripAs<host::PlannedIds>},
    {"JoinResult", &RoundTripAs<host::JoinResult>},
    {"PresentationMap", &RoundTripAs<host::PresentationMap>},
    {"LegacyExportManifest", &RoundTripAs<host::LegacyExportManifest>},
    {"LegacyExportChunk", &RoundTripAs<host::LegacyExportChunk>},
};

RoundTrip RootByType(std::string_view type) {
  for (const auto& [name, round_trip] : kRoots) {
    if (name == type) {
      return round_trip;
    }
  }
  return nullptr;
}

// (a) DC's Swift probe (DC tests/bindings/runtime/main.swift:30-45): every
// .bin decodes by its type and encodes to the same bytes.
TEST(DatacoreCodecTest, EveryReferenceCaseDecodesAndEncodesToItsBytes) {
  // DC's own floor style (DC crates/phi-runtime/src/host/convert_tests.rs:
  // 2738); the pinned corpus has 548.
  ASSERT_GE(corpus::kCaseCount, 540u);
  for (size_t i = 0; i < corpus::kCaseCount; ++i) {
    const corpus::Case& reference = corpus::kCases[i];
    RoundTrip round_trip = RootByType(reference.type);
    ASSERT_NE(nullptr, round_trip)
        << reference.name << " names the type " << reference.type
        << ", which the test does not know";
    std::string written;
    DecodeError why = DecodeError::kTooLarge;
    ASSERT_TRUE(round_trip(reference.bytes, &written, &why))
        << reference.name << ": " << static_cast<int>(why);
    EXPECT_EQ(reference.bytes, written) << reference.name;
  }
}

TEST(DatacoreCodecTest, TheCasesNameExactlyTheTenRoots) {
  std::set<std::string_view> types;
  for (size_t i = 0; i < corpus::kCaseCount; ++i) {
    types.insert(corpus::kCases[i].type);
  }
  std::set<std::string_view> roots;
  for (const auto& [name, round_trip] : kRoots) {
    roots.insert(name);
  }
  EXPECT_EQ(roots, types);
  EXPECT_EQ(nullptr, RootByType("Command"));
}

// (b) Field by field, each expectation from the case's .txt.

TEST(DatacoreCodecTest, CoreInfo) {
  // core_info.txt
  const auto info = DecodeCase<host::CoreInfo>("core_info");
  EXPECT_EQ(1u, info.abi_major);
  EXPECT_EQ(69u, info.abi_minor);
  EXPECT_EQ("0.6.2", info.core_version);
  EXPECT_EQ(1u, info.host_schema);
  EXPECT_EQ(13u, info.data_schema);
  EXPECT_EQ(16777216u, info.max_message_bytes);
}

TEST(DatacoreCodecTest, OpenRequest) {
  // open_request_active.txt
  const auto request = DecodeCase<host::OpenRequest>("open_request_active");
  EXPECT_EQ("backend", request.backend_identity);
  EXPECT_EQ("account", request.account_storage_id);
  EXPECT_EQ("/accounts/a", request.control_directory);
  EXPECT_EQ("data.sqlite", request.data_file);
  EXPECT_FALSE(request.no_legacy_source);
  EXPECT_FALSE(request.migration);
}

TEST(DatacoreCodecTest, PlannedIdsOfACreation) {
  // planned_ids_created.txt
  const auto planned = DecodeCase<host::PlannedIds>("planned_ids_created");
  const auto* created = std::get_if<host::PlannedIds::kCreated>(&planned.kind);
  ASSERT_NE(nullptr, created);
  EXPECT_EQ((std::vector<std::string>{"row-1", "row-2"}), created->ids);
}

// The ExecuteCommand of a Submission case; a failure is reported.
host::ExecuteCommand ExecuteOf(std::string_view name) {
  const auto submission = DecodeCase<host::Submission>(name);
  const auto* execute =
      std::get_if<host::Submission::kExecute>(&submission.work);
  if (!execute) {
    ADD_FAILURE() << name << " holds no execute";
    return host::ExecuteCommand();
  }
  return *execute;
}

TEST(DatacoreCodecTest, ACommandInAOneofWithoutTheOptionalRevision) {
  // submission_create_space.txt
  const auto execute = ExecuteOf("submission_create_space");
  EXPECT_EQ(std::string(16, '\021'), execute.operation);
  EXPECT_EQ(std::string(16, '\002'), execute.store);
  EXPECT_FALSE(execute.expected_revision.has_value());
  ASSERT_TRUE(execute.command.has_value());
  const host::Command command = execute.command.value_or(host::Command{});
  const auto* create = std::get_if<host::Command::kCreateSpace>(&command.kind);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ("Profile 1", create->profile);
  EXPECT_EQ("Work \345\267\245\344\275\234", create->name);
  EXPECT_EQ("#123456", create->color_hex);
  EXPECT_EQ("phi:work", create->icon_name);
  EXPECT_EQ("Bookmarks", create->root_title);
  EXPECT_EQ(std::optional<std::string>("default-space"), create->after);
}

TEST(DatacoreCodecTest, PackedPanesAndAnOptionalInt64OfZero) {
  // submission_create_pins_panes.txt
  const auto execute = ExecuteOf("submission_create_pins_panes");
  ASSERT_TRUE(execute.command.has_value());
  const host::Command command = execute.command.value_or(host::Command{});
  const auto* pins = std::get_if<host::Command::kCreatePins>(&command.kind);
  ASSERT_NE(nullptr, pins);
  // `index: 0` is written: an optional member set to zero is present.
  EXPECT_EQ(std::optional<int64_t>(0), pins->index);
  EXPECT_EQ(0, pins->scope_generation);
  ASSERT_TRUE(pins->owner.has_value());
  const host::PinOwner owner = pins->owner.value_or(host::PinOwner{});
  const auto* profile = std::get_if<host::PinOwner::kProfile>(&owner.kind);
  ASSERT_NE(nullptr, profile);
  EXPECT_EQ("Profile 1", *profile);
  ASSERT_EQ(4u, pins->entries.size());
  EXPECT_EQ("Solo", pins->entries[0].title);
  EXPECT_TRUE(pins->entries[0].panes.empty());
  EXPECT_FALSE(pins->entries[0].layout.has_value());
  EXPECT_FALSE(pins->entries[0].partner.has_value());
  ASSERT_TRUE(pins->entries[0].url.has_value());
  const host::UrlInput solo_url =
      pins->entries[0].url.value_or(host::UrlInput{});
  const auto* serialized =
      std::get_if<host::UrlInput::kSerialized>(&solo_url.kind);
  ASSERT_NE(nullptr, serialized);
  EXPECT_EQ("https://solo.test/", *serialized);
  EXPECT_EQ("C", pins->entries[1].title);
  EXPECT_EQ(std::optional<std::string>("grid"), pins->entries[1].layout);
  EXPECT_EQ((std::vector<uint32_t>{3, 1, 2}), pins->entries[1].panes);
  ASSERT_TRUE(pins->entries[2].url.has_value());
  const host::UrlInput text_url =
      pins->entries[2].url.value_or(host::UrlInput{});
  const auto* user_text =
      std::get_if<host::UrlInput::kUserText>(&text_url.kind);
  ASSERT_NE(nullptr, user_text);
  EXPECT_EQ("a.test", *user_text);
  EXPECT_EQ("B", pins->entries[3].title);
}

TEST(DatacoreCodecTest, AnOptionalUint32OfZeroIsPresent) {
  // submission_create_pins.txt
  const auto execute = ExecuteOf("submission_create_pins");
  ASSERT_TRUE(execute.command.has_value());
  const host::Command command = execute.command.value_or(host::Command{});
  const auto* pins = std::get_if<host::Command::kCreatePins>(&command.kind);
  ASSERT_NE(nullptr, pins);
  ASSERT_EQ(2u, pins->entries.size());
  EXPECT_EQ(std::optional<uint32_t>(1), pins->entries[0].partner);
  EXPECT_EQ(std::optional<uint32_t>(0), pins->entries[1].partner);
  EXPECT_EQ("", pins->entries[1].title);
}

TEST(DatacoreCodecTest, APresentationValueOfThreeDoubles) {
  // submission_set_space_presentation_slider.txt
  auto execute = ExecuteOf("submission_set_space_presentation_slider");
  ASSERT_TRUE(execute.command.has_value());
  const host::Command command = execute.command.value_or(host::Command{});
  const auto* slider =
      std::get_if<host::Command::kSetSpacePresentation>(&command.kind);
  ASSERT_NE(nullptr, slider);
  EXPECT_EQ("space-1", slider->space);
  const auto* value =
      std::get_if<host::SetSpacePresentation::kPureThemeSlider>(&slider->value);
  ASSERT_NE(nullptr, value);
  EXPECT_EQ(37.5, *value);
  // submission_set_space_presentation_not_finite.txt: the third double.
  execute = ExecuteOf("submission_set_space_presentation_not_finite");
  ASSERT_TRUE(execute.command.has_value());
  const host::Command not_finite_command =
      execute.command.value_or(host::Command{});
  const auto* not_finite = std::get_if<host::Command::kSetSpacePresentation>(
      &not_finite_command.kind);
  ASSERT_NE(nullptr, not_finite);
  EXPECT_EQ(host::SetSpacePresentation::kOverlayDarkSaturation,
            not_finite->value.index());
  const auto* nan =
      std::get_if<host::SetSpacePresentation::kOverlayDarkSaturation>(
          &not_finite->value);
  ASSERT_NE(nullptr, nan);
  EXPECT_TRUE(std::isnan(*nan));
}

TEST(DatacoreCodecTest, AnEffectCompletion) {
  // effect_completion_space_hidden.txt
  const auto completion =
      DecodeCase<host::EffectCompletion>("effect_completion_space_hidden");
  ASSERT_TRUE(completion.token.has_value());
  const host::EffectToken token =
      completion.token.value_or(host::EffectToken{});
  EXPECT_EQ(3u, token.mount);
  EXPECT_EQ(2u, token.serial);
  const auto* hidden =
      std::get_if<host::EffectCompletion::kSpaceHidden>(&completion.result);
  ASSERT_NE(nullptr, hidden);
  EXPECT_EQ(host::SpaceHideOutcome::kHidden, hidden->outcome);
}

TEST(DatacoreCodecTest, AnHttpAnswerWithRepeatedStrings) {
  // effect_completion_http_retry_after.txt
  const auto completion =
      DecodeCase<host::EffectCompletion>("effect_completion_http_retry_after");
  ASSERT_TRUE(completion.token.has_value());
  const host::EffectToken token =
      completion.token.value_or(host::EffectToken{});
  EXPECT_EQ(5u, token.mount);
  EXPECT_EQ(6u, token.serial);
  const auto* http =
      std::get_if<host::EffectCompletion::kHttp>(&completion.result);
  ASSERT_NE(nullptr, http);
  const auto* response = std::get_if<host::HttpAnswer::kResponse>(&http->kind);
  ASSERT_NE(nullptr, response);
  EXPECT_EQ(503u, response->status);
  EXPECT_EQ("", response->body);
  EXPECT_EQ((std::vector<std::string>{"Tue, 14 Nov 2023 22:13:20 GMT",
                                      "Tue, 14 Nov 2023 22:13:21 GMT"}),
            response->date);
  EXPECT_EQ((std::vector<std::string>{"5"}), response->retry_after);
}

TEST(DatacoreCodecTest, AnEventWithARepeatedMessage) {
  // event_changed.txt
  const auto event = DecodeCase<host::Event>("event_changed");
  const auto* changed = std::get_if<host::Event::kChanged>(&event.kind);
  ASSERT_NE(nullptr, changed);
  EXPECT_EQ(7, changed->revision);
  ASSERT_EQ(2u, changed->families.size());
  EXPECT_EQ(host::Family::kProfiles, changed->families[0].family);
  EXPECT_EQ(host::Family::kSpaces, changed->families[1].family);
}

TEST(DatacoreCodecTest, ANegativeRevision) {
  // event_mount_ready_negative.txt
  const auto event = DecodeCase<host::Event>("event_mount_ready_negative");
  const auto* ready = std::get_if<host::Event::kMountReady>(&event.kind);
  ASSERT_NE(nullptr, ready);
  EXPECT_EQ(std::string(16, '\007'), ready->store);
  EXPECT_EQ(-1, ready->revision);
}

TEST(DatacoreCodecTest, AJoinResultWithAnEmptyMessageInAOneof) {
  // join_result.txt
  const auto result = DecodeCase<host::JoinResult>("join_result");
  EXPECT_EQ(host::CloseReport::kClean, result.report);
  ASSERT_EQ(2u, result.undelivered.size());
  const auto* completed =
      std::get_if<host::Event::kCompleted>(&result.undelivered[0].kind);
  ASSERT_NE(nullptr, completed);
  EXPECT_EQ(1u, completed->ticket);
  // `receipt { }`: set, though empty.
  EXPECT_EQ(host::Completed::kReceipt, completed->result.index());
  const auto* closed =
      std::get_if<host::Event::kClosed>(&result.undelivered[1].kind);
  ASSERT_NE(nullptr, closed);
  EXPECT_EQ(host::CloseReport::kClean, closed->report);
  EXPECT_FALSE(closed->error.has_value());
}

TEST(DatacoreCodecTest, AnEmptyMemberAmongSeveralOfOneType) {
  // event_completed_cancelled.txt: `cancelled { }`, one of three Empty
  // members of Completed.result; the ticket is the largest uint64.
  const auto event = DecodeCase<host::Event>("event_completed_cancelled");
  const auto* completed = std::get_if<host::Event::kCompleted>(&event.kind);
  ASSERT_NE(nullptr, completed);
  EXPECT_EQ(std::numeric_limits<uint64_t>::max(), completed->ticket);
  EXPECT_EQ(host::Completed::kCancelled, completed->result.index());
}

TEST(DatacoreCodecTest, ThePresentationMap) {
  // presentation_map.txt
  const auto map = DecodeCase<host::PresentationMap>("presentation_map");
  ASSERT_EQ(22u, map.rejections.size());
  EXPECT_EQ(host::RejectionCode::kStaleRevision, map.rejections[0].code);
  EXPECT_EQ(host::Presentation::kRefreshAndRetry,
            map.rejections[0].presentation);
  EXPECT_EQ(host::RejectionCode::kScopeApplicationBlocked,
            map.rejections[21].code);
  ASSERT_EQ(19u, map.store_errors.size());
  EXPECT_EQ(host::StoreErrorCode::kOther, map.store_errors[18].code);
  EXPECT_EQ(host::Presentation::kFailed, map.store_errors[18].presentation);
  ASSERT_EQ(10u, map.mount_failures.size());
  EXPECT_EQ(host::MountFailure::kLockBusy, map.mount_failures[0].failure);
  EXPECT_EQ(host::Presentation::kCancelled, map.cancelled);
  EXPECT_EQ(host::Presentation::kOutcomeUnknown, map.interrupted);
  EXPECT_EQ(host::Presentation::kRestartRequired, map.retired);
}

// (c) What is refused.

TEST(DatacoreCodecTest, AnAppendedUnknownFieldIsRefused) {
  const corpus::Case* info = FindCase("core_info");
  ASSERT_NE(nullptr, info);
  // Field 100, varint 1.
  const std::string bytes = std::string(info->bytes) + Bytes({0xa0, 0x06, 1});
  DecodeError why = DecodeError::kTooLarge;
  EXPECT_FALSE(host::Decode<host::CoreInfo>(bytes, &why).has_value());
  EXPECT_EQ(DecodeError::kUnknownField, why);
}

TEST(DatacoreCodecTest, AnUnknownEnumValueIsRefused) {
  host::EffectCompletion completion;
  completion.result.emplace<host::EffectCompletion::kSpaceHidden>().outcome =
      host::SpaceHideOutcome::kHidden;
  const std::string encoded = host::Encode(completion);
  // result (one byte tag), length 2, outcome (field 1) = 1.
  ASSERT_EQ(4u, encoded.size());
  ASSERT_EQ(Bytes({0x02, 0x08, 0x01}), encoded.substr(1));
  // The same with outcome 9999.
  const std::string bytes =
      encoded.substr(0, 1) + Bytes({0x03, 0x08, 0x8f, 0x4e});
  DecodeError why = DecodeError::kTooLarge;
  EXPECT_FALSE(host::Decode<host::EffectCompletion>(bytes, &why).has_value());
  EXPECT_EQ(DecodeError::kUnknownEnum, why);
}

TEST(DatacoreCodecTest, EveryCutCaseIsTruncatedOrItsOwnPrefix) {
  // A cut inside a field is truncated; a cut between two fields leaves a
  // shorter message that encodes to exactly the bytes kept.
  size_t cuts = 0;
  for (size_t i = 0; i < corpus::kCaseCount; ++i) {
    const corpus::Case& reference = corpus::kCases[i];
    RoundTrip round_trip = RootByType(reference.type);
    ASSERT_NE(nullptr, round_trip);
    for (size_t length = 0; length < reference.bytes.size(); ++length) {
      const std::string_view cut = reference.bytes.substr(0, length);
      std::string written;
      DecodeError why = DecodeError::kTooLarge;
      if (round_trip(cut, &written, &why)) {
        EXPECT_EQ(cut, written) << reference.name << " cut at " << length;
      } else {
        EXPECT_EQ(DecodeError::kTruncated, why)
            << reference.name << " cut at " << length;
        ++cuts;
      }
    }
  }
  EXPECT_GT(cuts, 0u);
}

TEST(DatacoreCodecTest, AnUnsetOneofEncodesAsNothing) {
  EXPECT_EQ("", host::Encode(host::Event()));
  EXPECT_EQ("", host::Encode(host::Submission()));
  host::Submission submission;
  submission.work.emplace<host::Submission::kExecute>();
  // An empty member is written: tag and length zero.
  EXPECT_EQ(Bytes({0x0a, 0x00}), host::Encode(submission));
}

TEST(DatacoreCodecTest, ASecondSingularMessageReplacesTheFirst) {
  // token { mount: 3 } then token { serial: 2 }: not merged (wire.rs
  // Field::message decodes afresh).
  DecodeError why = DecodeError::kTooLarge;
  const auto completion = host::Decode<host::EffectCompletion>(
      Bytes({0x0a, 0x02, 0x08, 0x03, 0x0a, 0x02, 0x10, 0x02}), &why);
  ASSERT_TRUE(completion.has_value());
  const host::EffectCompletion decoded =
      completion.value_or(host::EffectCompletion{});
  ASSERT_TRUE(decoded.token.has_value());
  const host::EffectToken token = decoded.token.value_or(host::EffectToken{});
  EXPECT_EQ(0u, token.mount);
  EXPECT_EQ(2u, token.serial);
}

TEST(DatacoreCodecTest, AMessageOverTheLimitIsRefused) {
  const std::string bytes(host::kMaxMessageBytes + 1, '\0');
  DecodeError why = DecodeError::kDepth;
  EXPECT_FALSE(host::Decode<host::CoreInfo>(bytes, &why).has_value());
  EXPECT_EQ(DecodeError::kTooLarge, why);
}

// (e) The codec was generated from the schema the lock pins.
TEST(DatacoreCodecTest, TheGeneratedCodecIsOfTheLockedSchema) {
  EXPECT_EQ(std::string_view(PHI_DATACORE_PROTO_SHA256), host::kProtoSha256);
}

}  // namespace
}  // namespace phi_datacore
