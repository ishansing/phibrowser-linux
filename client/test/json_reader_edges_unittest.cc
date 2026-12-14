// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// What base::JSONReader does, with JSON_PARSE_RFC and with
// JSON_REPLACE_INVALID_CHARACTERS added, with the inputs of the edge tests of
// the client's readers that are built on it (shell_json_unittest.cc,
// restore_answer_unittest.cc, overlay_json_edges_unittest.cc) and with some
// that older tests of the shell page reader pin. What those readers answer is
// in those files.

constexpr char kNo[] = "rejected";
// U+FFFD in UTF-8.
#define UTF8_FFFD "\xEF\xBF\xBD"

// The start of a set_sidebar_width message, a whole good one, and its
// members as they follow another one.
#define SIDEBAR_HEAD R"({"v":1,"type":"set_sidebar_width",)"
#define SIDEBAR_GOOD SIDEBAR_HEAD R"("width":300})"
#define SIDEBAR_TAIL R"("v":1,"type":"set_sidebar_width","width":300})"
#define NAVIGATE_HEAD R"({"v":1,"type":"navigate","text":")"

// What `value` is, in short.
std::string Describe(const base::Value& value) {
  if (value.is_string()) {
    return "string " + value.GetString();
  }
  if (value.is_int()) {
    return "int " + std::to_string(value.GetInt());
  }
  if (value.is_double()) {
    return "double " + std::to_string(value.GetDouble());
  }
  if (value.is_bool()) {
    return value.GetBool() ? "true" : "false";
  }
  if (value.is_list()) {
    return "list of " + std::to_string(value.GetList().size());
  }
  return value.is_dict() ? "object" : "null";
}

// The whole document, or its member `member` when one is named.
std::string Read(const std::string& json, const char* member, int options) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(json, options);
  if (!value) {
    return kNo;
  }
  if (!member) {
    return Describe(*value);
  }
  const base::Value* found =
      value->is_dict() ? value->GetDict().Find(member) : nullptr;
  return found ? Describe(*found) : "no member";
}

struct Row {
  std::string json;
  const char* member;
  std::string rfc;
  std::string replace;
};

// A row on which both option sets agree.
Row Both(std::string json, const char* member, const std::string& expected) {
  return {std::move(json), member, expected, expected};
}

TEST(JsonReaderEdgesTest, EveryEdgeOfTheClientsReaders) {
  const std::string digits(400, '9');
  const Row rows[] = {
      // The shell page reader's edges.
      Both(std::string("/* c */") + SIDEBAR_GOOD, nullptr, kNo),
      Both(std::string("// c\n") + SIDEBAR_GOOD, nullptr, kNo),
      Both(R"({"v":1,/* c */"type":"set_sidebar_width","width":300})", nullptr,
           kNo),
      Both(std::string(SIDEBAR_GOOD) + "/* c */", nullptr, kNo),
      Both(std::string(SIDEBAR_GOOD) + "// c", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":300,"a":"\x41"})", nullptr, kNo),
      Both(std::string("\xEF\xBB\xBF") + SIDEBAR_GOOD, "width", "int 300"),
      Both(SIDEBAR_HEAD R"("width":300,"a":1e400})", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":300,"a":-1e400})", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":300,"a":)" + digits + "}", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":1e400})", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":-1e400})", nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":)" + digits + "}", nullptr, kNo),
      {NAVIGATE_HEAD "a\x80z\"}", "text", kNo, "string a" UTF8_FFFD "z"},
      {NAVIGATE_HEAD "a\xC3\"}", "text", kNo, "string a" UTF8_FFFD},
      {NAVIGATE_HEAD "a\xE2\x82\"}", "text", kNo, "string a" UTF8_FFFD},
      {NAVIGATE_HEAD "a\xC1\x81z\"}", "text", kNo,
       "string a" UTF8_FFFD UTF8_FFFD "z"},
      {NAVIGATE_HEAD "a\xED\xA0\x80z\"}", "text", kNo,
       "string a" UTF8_FFFD UTF8_FFFD UTF8_FFFD "z"},
      Both(NAVIGATE_HEAD R"(a\u0000b"})", "text",
           std::string("string a\0b", 10)),
      {NAVIGATE_HEAD R"(\ud83d\u0041"})", "text", kNo, "string " UTF8_FFFD},
      Both(R"({"v":1,"\u0074ype":"set_sidebar_width","width":300})", "type",
           "string set_sidebar_width"),
      Both(SIDEBAR_HEAD R"("width":"x","width":300})", "width", "int 300"),
      Both(SIDEBAR_HEAD R"("width":300,"width":"x"})", "width", "string x"),
      Both(R"({"v":1,"type":7,"type":"set_sidebar_width","width":300})", "type",
           "string set_sidebar_width"),
      Both(R"({"v":1,"type":"set_sidebar_width","type":7,"width":300})", "type",
           "int 7"),
      Both(R"({"v":1,"type":"navigate","text":5,"text":"x"})", "text",
           "string x"),
      Both(R"({"v":1,"type":"tab_set_muted","id":1,"muted":3,"muted":true})",
           "muted", "true"),
      Both(R"({"v":1,"type":"tab_set_muted","id":1,"muted":true,"muted":3})",
           "muted", "int 3"),
      Both(SIDEBAR_HEAD R"("width":01,"width":300})", nullptr, kNo),

      {NAVIGATE_HEAD R"(\ud83dx"})", "text", kNo, "string " UTF8_FFFD "x"},
      {NAVIGATE_HEAD R"(\ude00"})", "text", kNo, "string " UTF8_FFFD},
      Both(R"({"v":1,"type":"navigate","text":"x","text":5})", "text", "int 5"),

      // Inputs that older tests of that reader pin, byte for byte.
      Both(R"({"s":"\ud83d\ude00",)" SIDEBAR_TAIL, "s",
           "string \xF0\x9F\x98\x80"),
      {R"({"s":"\ud83dx",)" SIDEBAR_TAIL, "s", kNo, "string " UTF8_FFFD "x"},
      {R"({"s":"\ude00",)" SIDEBAR_TAIL, "s", kNo, "string " UTF8_FFFD},
      Both("{\"v\":1,\"type\":\"set_side\nbar_width\",\"width\":300}", nullptr,
           kNo),
      Both(R"({"a":01,)" SIDEBAR_TAIL, nullptr, kNo),
      Both(R"({"a":1.,)" SIDEBAR_TAIL, nullptr, kNo),
      Both(SIDEBAR_HEAD R"("width":300,})", nullptr, kNo),
      // Read takes any top-level value; ReadDict is what refuses this one.
      Both("[]", nullptr, "list of 0"),

      // RestoreTabs' answer.
      Both(R"({"\u006b":42})", "k", "int 42"),
      Both(R"({"a\/b":7})", "a/b", "int 7"),
      Both(R"({"a\nb":7,"k":42})", "k", "int 42"),
      Both(R"({"a\"\\b":7})", "a\"\\b", "int 7"),
      Both("{\"a\nb\":7}", nullptr, kNo),
      {"{\"a\x80\":7}", "a" UTF8_FFFD, kNo, "int 7"},
      Both(R"({"":5})", "", "int 5"),
      Both(R"({"":5,"k":42})", "k", "int 42"),
      Both(R"({"k":2147483647})", "k", "int 2147483647"),
      Both(R"({"k":2147483648})", "k", "double 2147483648.000000"),
      Both(R"({"j":2147483648,"k":42})", "k", "int 42"),
      Both(R"({"j":-3,"k":42})", "j", "int -3"),
      Both(R"({"k":-0})", "k", "double -0.000000"),
      Both(R"({"k":5.0})", "k", "double 5.000000"),
      Both(R"({"k":5e0})", "k", "double 5.000000"),
      Both(R"({"k":5E0})", "k", "double 5.000000"),
      Both(R"({"j":5.0,"k":42})", "k", "int 42"),
      Both(R"({"k":05})", nullptr, kNo),
      Both("\r\n\t {\r\"k\"\n:\t42\r}\r\n", "k", "int 42"),
      Both("{\v\"k\":42}", nullptr, kNo),
      Both("{\"k\":42}\f", nullptr, kNo),
      Both("\xEF\xBB\xBF{\"k\":42}", "k", "int 42"),
      Both(R"({/* c */"k":42})", nullptr, kNo),
      Both(R"({"j":{"a":1},"k":42})", "k", "int 42"),
      Both(R"({"k":42,})", nullptr, kNo),
      Both(R"({"k":1,"k":2})", "k", "int 2"),
      Both(R"({"k":1,"k":0})", "k", "int 0"),

      // The overlay panels' arrays.
      Both(R"([[1,2],{"a":[3,4],"b":5},6])", nullptr, "list of 3"),
      Both(R"(["a,]\"b",2])", nullptr, "list of 2"),
      Both("[]", nullptr, "list of 0"),
      Both(" [ \t\r\n] \n", nullptr, "list of 0"),
      Both("[1,2", nullptr, kNo),
      Both("[1,[2]", nullptr, kNo),
      Both(R"(["a])", nullptr, kNo),
      Both("", nullptr, kNo),
      Both("{}", nullptr, "object"),
      Both(R"("[1]")", nullptr, "string [1]"),
      Both("5", nullptr, "int 5"),
      Both("[1] x", nullptr, kNo),
      Both("[1][2]", nullptr, kNo),
      Both("[1,]", nullptr, kNo),
      Both("[,,]", nullptr, kNo),
      Both("[1 2]", nullptr, kNo),
      Both("[1}", nullptr, kNo),
      Both("[abc]", nullptr, kNo),
  };
  for (const Row& row : rows) {
    EXPECT_EQ(row.rfc, Read(row.json, row.member, base::JSON_PARSE_RFC))
        << row.json;
    EXPECT_EQ(row.replace, Read(row.json, row.member,
                                base::JSON_PARSE_RFC |
                                    base::JSON_REPLACE_INVALID_CHARACTERS))
        << row.json;
  }
}

// `levels` counts the outer object: that many containers are open at the
// deepest point (the same documents as the shell page reader's test).
std::string Nested(size_t levels, bool objects) {
  std::string value;
  if (objects) {
    for (size_t i = 2; i < levels; ++i) {
      value += R"({"a":)";
    }
    value += "{}" + std::string(levels - 2, '}');
  } else {
    value = std::string(levels - 1, '[') + std::string(levels - 1, ']');
  }
  return SIDEBAR_HEAD R"("width":300,"a":)" + value + "}";
}

// A limit of N admits N - 1 levels. The shell page reader admits 32, so a
// max_depth of 32 is one level stricter than it.
TEST(JsonReaderEdgesTest, TheDepthLimit) {
  struct Case {
    size_t levels;
    bool by_default;  // max_depth 200
    bool at_32;
    bool at_33;
  };
  const Case cases[] = {
      {31, true, true, true},     {32, true, false, true},
      {33, true, false, false},   {199, true, false, false},
      {200, false, false, false}, {201, false, false, false},
  };
  for (const int options :
       {int{base::JSON_PARSE_RFC},
        base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS}) {
    for (const Case& c : cases) {
      for (const bool objects : {false, true}) {
        const std::string json = Nested(c.levels, objects);
        EXPECT_EQ(c.by_default,
                  base::JSONReader::Read(json, options).has_value())
            << c.levels << " " << objects;
        EXPECT_EQ(c.at_32,
                  base::JSONReader::Read(json, options, 32).has_value())
            << c.levels << " " << objects;
        EXPECT_EQ(c.at_33,
                  base::JSONReader::Read(json, options, 33).has_value())
            << c.levels << " " << objects;
      }
    }
  }
}

}  // namespace
}  // namespace phi_client
