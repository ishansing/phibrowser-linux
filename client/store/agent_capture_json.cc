// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_capture_json.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

namespace {

// The Phi window's shell page (the framework's chrome://phi-shell/ with the
// empty page path, shell_kind.h page_path).
constexpr char kShellPageUrl[] = "chrome://phi-shell/";

// Read only: the page's size in CSS pixels, its device scale, whether it is
// dark (the colour scheme its --bg follows, ui/src/app/shell.css:10-15 and
// :44-46), its content area as the page itself reports it to the client
// (ui/src/app/App.tsx useContentRect: the rounded box of main.content), and
// the Space its strip shows as current (ui/src/app/SpaceStrip.tsx: the
// pressed item's data-space-id; "" for none).
constexpr char kMeasureExpression[] =
    "JSON.stringify((() => {"
    " const c = document.querySelector('main.content');"
    " const b = c ? c.getBoundingClientRect() : null;"
    " const s = document.querySelector("
    "  'button.space-item[aria-pressed=true]');"
    " return [innerWidth, innerHeight, devicePixelRatio,"
    "  document.documentElement.dataset.windowMode === 'incognito' ||"
    "   matchMedia('(prefers-color-scheme: dark)').matches,"
    "  b ? [Math.round(b.left), Math.round(b.top), Math.round(b.width),"
    "   Math.round(b.height)] : null,"
    "  s ? s.dataset.spaceId || '' : ''];"
    "})())";

std::string Write(const base::Value& value) {
  std::string json;
  base::JSONWriter::Write(value, &json);
  return json;
}

std::string Request(int id, const char* method, base::DictValue params) {
  base::DictValue message;
  message.Set("id", id);
  message.Set("method", method);
  message.Set("params", std::move(params));
  return Write(base::Value(std::move(message)));
}

std::optional<int> WholeNumber(const base::Value& value) {
  return value.is_int() ? std::optional<int>(value.GetInt()) : std::nullopt;
}

}  // namespace

AgentCapturePayload ReadAgentCapturePayload(std::string_view payload_json) {
  AgentCapturePayload out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(payload_json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  out.is_object = true;
  if (const std::string* task_id = dict->FindString("taskId")) {
    out.task_id = *task_id;
  }
  out.has_out_path = dict->Find("outPath") != nullptr;
  const std::string* web_path = dict->FindString("webPath");
  if (web_path && !web_path->empty()) {
    out.web_path = *web_path;
  }
  return out;
}

std::string AgentCapturePathJson(const std::string& path) {
  base::DictValue answer;
  answer.Set("path", path);
  return Write(base::Value(std::move(answer)));
}

std::vector<std::string> ShellPageTargets(std::string_view discovery_json) {
  std::vector<std::string> ids;
  const std::optional<base::Value> document =
      base::JSONReader::Read(discovery_json, base::JSON_PARSE_RFC);
  const base::ListValue* list = document ? document->GetIfList() : nullptr;
  if (!list) {
    return ids;
  }
  for (const base::Value& entry : *list) {
    const base::DictValue* target = entry.GetIfDict();
    if (!target) {
      continue;
    }
    const std::string* id = target->FindString("id");
    const std::string* type = target->FindString("type");
    const std::string* url = target->FindString("url");
    if (id && type && url && *type == "page" && *url == kShellPageUrl) {
      ids.push_back(*id);
    }
  }
  return ids;
}

std::string ShellPageMeasureRequest(int id) {
  base::DictValue params;
  params.Set("expression", kMeasureExpression);
  params.Set("returnByValue", true);
  return Request(id, "Runtime.evaluate", std::move(params));
}

std::string ShellPageCaptureRequest(int id) {
  base::DictValue params;
  params.Set("format", "png");
  return Request(id, "Page.captureScreenshot", std::move(params));
}

std::optional<int> DevToolsReplyId(std::string_view message) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  return dict ? dict->FindInt("id") : std::nullopt;
}

std::optional<ShellPageMetrics> ParseShellPageMetrics(std::string_view reply) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(reply, base::JSON_PARSE_RFC);
  const std::string* value =
      dict ? dict->FindStringByDottedPath("result.result.value") : nullptr;
  if (!value) {
    return std::nullopt;
  }
  const std::optional<base::Value> parsed =
      base::JSONReader::Read(*value, base::JSON_PARSE_RFC);
  const base::ListValue* list = parsed ? parsed->GetIfList() : nullptr;
  if (!list || list->size() != 6 || !(*list)[3].is_bool() ||
      !(*list)[4].is_list() || !(*list)[5].is_string() ||
      (!(*list)[2].is_double() && !(*list)[2].is_int())) {
    return std::nullopt;
  }
  const base::ListValue& box = (*list)[4].GetList();
  const std::optional<int> width = WholeNumber((*list)[0]);
  const std::optional<int> height = WholeNumber((*list)[1]);
  const double scale = (*list)[2].GetDouble();
  if (!width || !height || *width <= 0 || *height <= 0 || box.size() != 4 ||
      !(scale > 0) || scale > 16) {
    return std::nullopt;
  }
  ShellPageMetrics metrics;
  metrics.css_width = *width;
  metrics.css_height = *height;
  metrics.scale = scale;
  metrics.dark = (*list)[3].GetBool();
  metrics.space_id = (*list)[5].GetString();
  int* const fields[] = {&metrics.content.x, &metrics.content.y,
                         &metrics.content.width, &metrics.content.height};
  for (size_t i = 0; i < 4; ++i) {
    const std::optional<int> number = WholeNumber(box[i]);
    if (!number) {
      return std::nullopt;
    }
    *fields[i] = *number;
  }
  return metrics;
}

std::optional<std::string> ParseScreenshotPng(std::string_view reply) {
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(reply, base::JSON_PARSE_RFC);
  const std::string* data =
      dict ? dict->FindStringByDottedPath("result.data") : nullptr;
  std::string png;
  if (!data || !base::Base64Decode(*data, &png)) {
    return std::nullopt;
  }
  return png;
}

}  // namespace phi_client
