// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_json.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "client/agent_tasks.h"
#include "client/agent_verbs.h"
#include "client/phi_version.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kList[] =
    R"([{"id":"A","type":"page","title":"one","url":"file:///a"},)"
    R"({"id":"B","type":"page","title":"two","url":"file:///b"},)"
    R"({"type":"page","title":"no id"}])";

TEST(AgentJsonTest, AnEmptyAllowanceListsNothing) {
  EXPECT_EQ("[]",
            FilterTargetList(kList, [](const std::string&, const std::string&) {
              return false;
            }));
}

TEST(AgentJsonTest, TheFilterKeepsWhatIsVisibleAndHasAnId) {
  std::vector<std::string> asked;
  const std::optional<std::string> out = FilterTargetList(
      kList, [&asked](const std::string& id, const std::string& type) {
        asked.push_back(id + ":" + type);
        return id != "A";
      });
  EXPECT_EQ(R"([{"id":"B","title":"two","type":"page","url":"file:///b"}])",
            out);
  EXPECT_EQ((std::vector<std::string>{"A:page", "B:page", ":page"}), asked);
}

TEST(AgentJsonTest, AMalformedDocumentIsNoList) {
  const auto all = [](const std::string&, const std::string&) { return true; };
  EXPECT_EQ(std::nullopt, FilterTargetList("{}", all));
  EXPECT_EQ(std::nullopt, FilterTargetList("[1,", all));
  EXPECT_EQ(std::nullopt, FilterTargetList("", all));
}

TEST(AgentJsonTest, TheVersionDocumentMustBeAnObject) {
  EXPECT_TRUE(IsJsonObject(R"({"Browser":"Chrome/1"})"));
  EXPECT_FALSE(IsJsonObject("[]"));
  EXPECT_FALSE(IsJsonObject("{"));
}

using Action = AgentCdpVerdict::Action;

constexpr char kRefusalWithId7[] =
    R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
    R"("id":7})";

AgentCdpVerdict Judge(std::string_view message) {
  return JudgeBrowserSessionMessage(message);
}

std::string Command(const std::string& method,
                    const std::string& extra = std::string()) {
  return R"({"id":7,"method":")" + method + "\"" + extra + "}";
}

// Everything but Target.createTarget goes to the framework, whose scope is
// the only judge of what a session may reach (Windows RefusedCdpCommand,
// phi_control_server.cc:1434-1452). The names include what the client once
// refused.
constexpr const char* kForwarded[] = {
    "Target.getTargets",
    "Target.getBrowserContexts",
    "Browser.getVersion",
    "Fetch.enable",
    "Security.setIgnoreCertificateErrors",
    "Browser.setPermission",
    "Browser.setDownloadBehavior",
    "Browser.close",
    "Browser.crash",
    "Tracing.start",
    "Target.attachToBrowserTarget",
    "Target.exposeDevToolsProtocol",
    "Target.sendMessageToTarget",
    "Target.setAutoAttach",
    "Storage.getCookies",
    "Unknown.method",
};

TEST(AgentJsonTest, EveryMethodButCreateTargetIsForwarded) {
  for (const char* method : kForwarded) {
    for (const char* session : {"", R"(,"sessionId":"S1")"}) {
      const AgentCdpVerdict verdict =
          Judge(Command(method, std::string(session) + R"(,"params":{})"));
      EXPECT_EQ(Action::kForward, verdict.action) << method << session;
      EXPECT_EQ("", verdict.answer) << method << session;
    }
  }
}

TEST(AgentJsonTest, AttachToTargetIsForwardedForAnyTargetId) {
  for (const char* params : {R"({"targetId":"T-visible","flatten":true})",
                             R"({"targetId":"BROWSER","flatten":true})",
                             R"({})", R"({"targetId":5})", R"([])"}) {
    EXPECT_EQ(Action::kForward,
              Judge(Command("Target.attachToTarget",
                            std::string(R"(,"params":)") + params))
                  .action)
        << params;
  }
  EXPECT_EQ(Action::kForward, Judge(Command("Target.attachToTarget")).action);
}

TEST(AgentJsonTest, CreateTargetIsRefusedWithoutASessionIdWithItsId) {
  const AgentCdpVerdict verdict =
      Judge(Command("Target.createTarget", R"(,"params":{"url":"file:///x"})"));
  EXPECT_EQ(Action::kAnswer, verdict.action);
  EXPECT_EQ(kRefusalWithId7, verdict.answer);
}

TEST(AgentJsonTest, CreateTargetIsRefusedInAChildSessionWithItEchoed) {
  const AgentCdpVerdict child = Judge(
      R"({"id":3,"sessionId":"S1","method":"Target.createTarget","params":{}})");
  EXPECT_EQ(Action::kAnswer, child.action);
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
      R"("id":3,"sessionId":"S1"})",
      child.answer);
}

TEST(AgentJsonTest, CreateTargetWithAnEmptySessionIdIsRefusedAndItEchoed) {
  // Windows echoes any string sessionId (CdpNotAllowedReply, :596-598).
  const AgentCdpVerdict verdict =
      Judge(Command("Target.createTarget", R"(,"sessionId":"")"));
  EXPECT_EQ(Action::kAnswer, verdict.action);
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
      R"("id":7,"sessionId":""})",
      verdict.answer);
}

TEST(AgentJsonTest, ASessionIdThatIsNoStringIsNotEchoed) {
  for (const char* session : {R"(1)", R"(null)", R"({})"}) {
    const AgentCdpVerdict verdict = Judge(Command(
        "Target.createTarget", std::string(R"(,"sessionId":)") + session));
    EXPECT_EQ(Action::kAnswer, verdict.action) << session;
    EXPECT_EQ(kRefusalWithId7, verdict.answer) << session;
  }
}

TEST(AgentJsonTest, TheIdIsEchoedAsSent) {
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
      R"("id":"x"})",
      Judge(R"({"id":"x","method":"Target.createTarget"})").answer);
}

TEST(AgentJsonTest, ARefusedCommandWithoutAnIdIsAnsweredWithoutOne) {
  // Windows sets the id only when the command had one (:590-592): the
  // refusal is still answered, as Chromium answers a parse error without
  // an id.
  const AgentCdpVerdict verdict = Judge(R"({"method":"Target.createTarget"})");
  EXPECT_EQ(Action::kAnswer, verdict.action);
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"}})",
      verdict.answer);
}

// What is no JSON object or has no string method is Chromium's to answer
// (Windows parses only a candidate and forwards the rest, :1438-1445).
TEST(AgentJsonTest, WhatIsNoCommandIsForwarded) {
  for (const char* message :
       {R"({"id":7})", R"({"id":7,"method":5})", R"({"id":7,"method":null})",
        R"({"method":5})", R"({})", "[1]", "7", R"("Target.createTarget")",
        "not json", "", "{\"id\":7,",
        R"({"id":7,"method":["Target.createTarget"]})"}) {
    const AgentCdpVerdict verdict = Judge(message);
    EXPECT_EQ(Action::kForward, verdict.action) << message;
    EXPECT_EQ("", verdict.answer) << message;
  }
}

TEST(AgentJsonTest, OnlyTheMethodItselfCounts) {
  // The name in the parameters or another field does not make a refusal.
  EXPECT_EQ(Action::kForward,
            Judge(R"({"id":7,"method":"Target.getTargets",)"
                  R"("params":{"method":"Target.createTarget"}})")
                .action);
  EXPECT_EQ(Action::kForward, Judge(Command("Target.createTarget.x")).action);
  EXPECT_EQ(Action::kForward, Judge(Command("target.createTarget")).action);
  // A repeated key: the value judged is the one the reader keeps, and
  // the framework refuses a repeated method itself (crdtp
  // CBOR_DUPLICATE_MAP_KEY), so neither order reaches a handler unjudged.
  EXPECT_EQ(Action::kAnswer, Judge(R"({"id":7,"method":"Target.getTargets",)"
                                   R"("method":"Target.createTarget"})")
                                 .action);
  // The decoded name is judged: an escaped dot is still createTarget.
  // Windows tests the raw text first (:1438) and forwards this form.
  EXPECT_EQ(Action::kAnswer,
            Judge(R"({"id":7,"method":"Target.createTarget"})").action);
  // So is an escaped key: the framework decodes it the same way.
  EXPECT_EQ(Action::kAnswer,
            Judge(R"({"id":7,"method":"Target.createTarget"})").action);
}

AgentVerbResult EchoType(const std::string& type, const std::string& payload) {
  if (type == "fail") {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb, "no verb");
  }
  return AgentVerbResult::Ok(R"({"type":")" + type + R"(","payload":)" +
                             payload + "}");
}

TEST(AgentJsonTest, ProtocolOneCarriesTheAnswerAsAString) {
  EXPECT_EQ(
      R"({"id":4,"responseJson":"{\"ok\":true,\"payload\":{\"a\":1},\"type\":\"t\"}"})",
      AnswerControlMessage(R"({"id":4,"type":"t","payloadJson":"{\"a\":1}"})",
                           1, &EchoType));
  EXPECT_EQ(
      R"({"id":5,"responseJson":"{\"error\":\"unknown_verb\",\"ok\":false}"})",
      AnswerControlMessage(R"({"id":5,"type":"fail"})", 1, &EchoType));
  // An unparseable payloadJson is an empty payload (Windows :1215-1221).
  EXPECT_EQ(
      R"({"id":6,"responseJson":"{\"ok\":true,\"payload\":{},\"type\":\"t\"}"})",
      AnswerControlMessage(R"({"id":6,"type":"t","payloadJson":"nope"})", 1,
                           &EchoType));
}

TEST(AgentJsonTest, ProtocolOneMalformedMessages) {
  EXPECT_EQ(R"({"error":"missing type","id":1})",
            AnswerControlMessage(R"({"id":1})", 1, &EchoType));
  EXPECT_EQ(R"({"error":"bad json"})",
            AnswerControlMessage("not json", 1, &EchoType));
  EXPECT_EQ(R"({"error":"bad json"})",
            AnswerControlMessage("[1]", 1, &EchoType));
}

TEST(AgentJsonTest, ProtocolTwoCarriesTheAnswerAsAnObject) {
  EXPECT_EQ(R"({"id":4,"ok":true,"result":{"payload":{"a":1},"type":"t"}})",
            AnswerControlMessage(R"({"id":4,"type":"t","payload":{"a":1}})", 2,
                                 &EchoType));
  EXPECT_EQ(
      R"({"error":{"code":"unknown_verb","message":"no verb"},"id":5,"ok":false})",
      AnswerControlMessage(R"({"id":5,"type":"fail"})", 2, &EchoType));
}

TEST(AgentJsonTest, ProtocolTwoMalformedMessages) {
  EXPECT_EQ(R"({"error":{"code":"invalid_payload","message":"missing type"},)"
            R"("id":1,"ok":false})",
            AnswerControlMessage(R"({"id":1})", 2, &EchoType));
  EXPECT_EQ(
      R"({"error":{"code":"invalid_payload","message":"bad json"},"ok":false})",
      AnswerControlMessage("{", 2, &EchoType));
}

TEST(AgentVerbsTest, ErrorCodesAreWindowsClosedTable) {
  // Windows phi_verb_registry.cc:26-49, in order.
  const std::vector<std::string_view> expected = {
      "invalid_payload",
      "unknown_verb",
      "scope_not_allowed",
      "not_owner",
      "unknown_task",
      "space_not_open",
      "window_not_open",
      "user_denied",
      "origin_mismatch",
      "origin_changed",
      "capability_required",
      "user_space_operations_disabled",
      "test_rig_only",
      "pref_not_agent_settable",
      "confirm_required",
      "busy",
      "timeout",
      "create_failed",
      "create_timeout",
      "not_installed",
      "totp_not_supported",
      "internal"};
  const std::span<const std::string_view> names = AgentErrorCodeNames();
  EXPECT_EQ(expected,
            std::vector<std::string_view>(names.begin(), names.end()));
  EXPECT_EQ("unknown_verb", AgentErrorCodeName(AgentErrorCode::kUnknownVerb));
  EXPECT_EQ("internal", AgentErrorCodeName(AgentErrorCode::kInternal));
}

AgentPrincipal Admitted(int protocol) {
  return {protocol, std::string(64, 'c'), kAgentSpaceCapability, {}};
}

TEST(AgentVerbsTest, AnUnknownVerbIsUnknownVerb) {
  const AgentVerbResult result =
      DispatchAgentVerb("spaces.list", "{}", Admitted(2));
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kUnknownVerb, result.code);
  EXPECT_EQ("no verb named `spaces.list`", result.message);
}

TEST(AgentVerbsTest, AVerbNeedsItsCapability) {
  AgentPrincipal none = Admitted(2);
  none.capabilities = 0;
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.ping", "{}", none);
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kCapabilityRequired, result.code);
}

TEST(AgentVerbsTest, PingWithoutATaskAnswersOk) {
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.ping", "{}", Admitted(1));
  EXPECT_TRUE(result.ok);
  EXPECT_EQ("{}", result.fields_json);
}

// Mac handleAppInfo (AgentSpaceRouter.swift:105-119): which Phi build is
// answering, with no task and no gate; the version and build are the About
// window's, the channel this build's (a test build is a Canary one).
TEST(AgentVerbsTest, AppInfoNamesTheBuildThatAnswers) {
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.app.info", "{}", Admitted(2));
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(std::string(R"({"buildNumber":")") + kPhiBuild +
                R"(","channel":"canary","name":"Phi Browser","version":")" +
                kPhiVersion + R"("})",
            result.fields_json);
}

// Mac's words for the two channels (FeedbackOutbox.swift:1297-1316).
TEST(AgentVerbsTest, AppInfoNamesMacsWordForTheChannel) {
  EXPECT_NE(std::string::npos,
            AgentAppInfoJson(true).find(R"("channel":"canary")"));
  EXPECT_NE(std::string::npos,
            AgentAppInfoJson(false).find(R"("channel":"stable")"));
}

// Both rows need the agent's capability, as every verb of an agent Space.
TEST(AgentVerbsTest, TheTabIdAndAppInfoRowsNeedTheAgentCapability) {
  AgentPrincipal none = Admitted(2);
  none.capabilities = 0;
  for (const char* verb : {"agentSpace.resolveTabIds", "agentSpace.app.info"}) {
    EXPECT_EQ(AgentErrorCode::kCapabilityRequired,
              DispatchAgentVerb(verb, "{}", none).code)
        << verb;
  }
}

TEST(AgentVerbsTest, CapabilitiesSayWhatTheConnectionMayDo) {
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.capabilities", "{}", Admitted(2));
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(
      R"({"capabilities":["agentSpace"],"capabilityId":")" +
          std::string(64, 'c') +
          R"(","errorCodes":["invalid_payload","unknown_verb",)"
          R"("scope_not_allowed","not_owner","unknown_task","space_not_open",)"
          R"("window_not_open","user_denied","origin_mismatch",)"
          R"("origin_changed","capability_required",)"
          R"("user_space_operations_disabled","test_rig_only",)"
          R"("pref_not_agent_settable","confirm_required","busy","timeout",)"
          R"("create_failed","create_timeout","not_installed",)"
          R"("totp_not_supported","internal"],"grantedSpaces":[],)"
          R"("protocol":2,"tasks":[],)"
          R"("verbs":["agentSpace.ping","agentSpace.list",)"
          R"("agentSpace.capabilities","agentSpace.app.info",)"
          R"("agentSpace.create",)"
          R"("agentSpace.complete","agentSpace.getOwnership",)"
          R"("agentSpace.handoff","agentSpace.takeover",)"
          R"("agentSpace.setState","agentSpace.log","agentSpace.markError",)"
          R"("agentSpace.readUserMessages","agentSpace.openTab",)"
          R"("agentSpace.listProfiles",)"
          R"("agentSpace.panelSize","agentSpace.cursor","agentSpace.effect",)"
          R"("agentSpace.resolveTabIds",)"
          R"("agentSpace.getJavaScriptDialogState",)"
          R"("agentSpace.handleJavaScriptDialog",)"
          R"("agentSpace.urlRules.list","agentSpace.urlRules.add",)"
          R"("agentSpace.urlRules.update","agentSpace.urlRules.delete",)"
          R"("agentSpace.bookmarks.list","agentSpace.bookmarks.add",)"
          R"("agentSpace.bookmarks.addFolder","agentSpace.bookmarks.update",)"
          R"("agentSpace.bookmarks.move","agentSpace.bookmarks.remove",)"
          R"("agentSpace.pinnedTabs.list","agentSpace.pinnedTabs.add",)"
          R"("agentSpace.pinnedTabs.update","agentSpace.pinnedTabs.remove",)"
          R"("agentSpace.tabGroups.list",)"
          R"("agentSpace.tabGroups.create","agentSpace.tabGroups.update",)"
          R"("agentSpace.tabGroups.addTabs","agentSpace.tabGroups.removeTabs",)"
          R"("agentSpace.tabGroups.ungroup","agentSpace.tabGroups.close",)"
          R"("agentSpace.splitView.list","agentSpace.splitView.create",)"
          R"("agentSpace.splitView.update","agentSpace.splitView.swap",)"
          R"("agentSpace.splitView.remove",)"
          R"("agentSpace.downloads.list","agentSpace.downloads.get",)"
          R"("agentSpace.downloads.pause","agentSpace.downloads.resume",)"
          R"("agentSpace.downloads.cancel","agentSpace.downloads.remove",)"
          R"("agentSpace.captureWindow","agentSpace.readerArticle",)"
          R"("agentSpace.readerDocument","agentSpace.spaces.list",)"
          R"("agentSpace.spaces.listTabs","agentSpace.spaces.focus",)"
          R"("agentSpace.spaces.openTab","agentSpace.spaces.activate",)"
          R"("notification.show","agentSpace.spaces.create",)"
          R"("agentSpace.spaces.update","agentSpace.spaces.delete",)"
          R"("agentSpace.profiles.create","agentSpace.profiles.rename"]})",
      result.fields_json);
}

TEST(AgentVerbsTest, CapabilitiesListThePrincipalsTasks) {
  AgentPrincipal principal = Admitted(2);
  principal.tasks = {"a", "b"};
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.capabilities", "{}", principal);
  ASSERT_TRUE(result.ok);
  EXPECT_NE(std::string::npos, result.fields_json.find(R"("tasks":["a","b"])"));
}

// The task rows (Windows phi_verb_registry.cc:1161-1184): no
// handler here, the UI thread answers them.
TEST(AgentVerbsTest, TheTaskVerbsAreUiRows) {
  for (const char* type :
       {"agentSpace.create", "agentSpace.complete", "agentSpace.list"}) {
    const AgentVerbSpec* spec = FindAgentVerb(type, R"({"taskId":"t"})");
    ASSERT_NE(nullptr, spec) << type;
    EXPECT_EQ(nullptr, spec->handler) << type;
    EXPECT_TRUE(MayCallAgentVerb(*spec, Admitted(2))) << type;
  }
}

TEST(AgentVerbsTest, APingWithATaskIdIsTheTaskRow) {
  const AgentVerbSpec* with =
      FindAgentVerb("agentSpace.ping", R"({"taskId":"t"})");
  ASSERT_NE(nullptr, with);
  EXPECT_EQ(nullptr, with->handler);
  const AgentVerbSpec* without = FindAgentVerb("agentSpace.ping", "{}");
  ASSERT_NE(nullptr, without);
  EXPECT_NE(nullptr, without->handler);
}

TEST(AgentVerbsTest, AUiRowIsNeverRunHere) {
  const AgentVerbResult result =
      DispatchAgentVerb("agentSpace.list", "{}", Admitted(2));
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kInternal, result.code);
}

TEST(AgentJsonTest, AControlMessageIsReadOnBothWires) {
  std::string refusal;
  std::optional<AgentControlRequest> one = ReadControlMessage(
      R"({"id":4,"type":"agentSpace.ping","payloadJson":"{\"taskId\":\"t\"}"})",
      1, &refusal);
  ASSERT_TRUE(one.has_value());
  const AgentControlRequest one_read = one.value_or(AgentControlRequest());
  EXPECT_EQ(4, one_read.id);
  EXPECT_EQ("agentSpace.ping", one_read.type);
  EXPECT_EQ(R"({"taskId":"t"})", one_read.payload_json);
  std::optional<AgentControlRequest> two = ReadControlMessage(
      R"({"id":5,"type":"agentSpace.list","payload":{"a":1}})", 2, &refusal);
  ASSERT_TRUE(two.has_value());
  const AgentControlRequest two_read = two.value_or(AgentControlRequest());
  EXPECT_EQ(5, two_read.id);
  EXPECT_EQ(R"({"a":1})", two_read.payload_json);
  std::optional<AgentControlRequest> no_id =
      ReadControlMessage(R"({"type":"t"})", 2, &refusal);
  ASSERT_TRUE(no_id.has_value());
  const AgentControlRequest no_id_read = no_id.value_or(AgentControlRequest());
  EXPECT_FALSE(no_id_read.id.has_value());
  EXPECT_EQ("{}", no_id_read.payload_json);
}

TEST(AgentJsonTest, AMessageWithoutATypeIsRefusedAsTheEnvelopeDoes) {
  for (int protocol : {1, 2}) {
    std::string refusal;
    EXPECT_FALSE(ReadControlMessage(R"({"id":1})", protocol, &refusal));
    EXPECT_EQ(AnswerControlMessage(R"({"id":1})", protocol, &EchoType),
              refusal);
    EXPECT_FALSE(ReadControlMessage("not json", protocol, &refusal));
    EXPECT_EQ(AnswerControlMessage("not json", protocol, &EchoType), refusal);
  }
}

TEST(AgentJsonTest, ALaterReplyHasTheEnvelopesShape) {
  const AgentVerbResult ok = AgentVerbResult::Ok(R"({"windowId":7})");
  const AgentVerbResult fail =
      AgentVerbResult::Fail(AgentErrorCode::kUnknownTask);
  EXPECT_EQ(R"({"id":3,"responseJson":"{\"ok\":true,\"windowId\":7}"})",
            ControlReply(1, 3, ok));
  EXPECT_EQ(
      R"({"id":3,"responseJson":"{\"error\":\"unknown_task\",\"ok\":false}"})",
      ControlReply(1, 3, fail));
  EXPECT_EQ(R"({"id":3,"ok":true,"result":{"windowId":7}})",
            ControlReply(2, 3, ok));
  EXPECT_EQ(R"({"error":{"code":"unknown_task"},"id":3,"ok":false})",
            ControlReply(2, 3, fail));
  EXPECT_EQ(R"({"ok":true,"result":{"windowId":7}})",
            ControlReply(2, std::nullopt, ok));
}

TEST(AgentJsonTest, JsonObjectHasLooksAtTheTopLevelKeys) {
  EXPECT_TRUE(JsonObjectHas(R"({"taskId":"t"})", "taskId"));
  EXPECT_TRUE(JsonObjectHas(R"({"taskId":null})", "taskId"));
  EXPECT_FALSE(JsonObjectHas(R"({"a":{"taskId":"t"}})", "taskId"));
  EXPECT_FALSE(JsonObjectHas("[]", "taskId"));
  EXPECT_FALSE(JsonObjectHas("nope", "taskId"));
}

TEST(AgentJsonTest, ATaskPayloadNeedsAStringTaskId) {
  const AgentTaskPayload full = ReadAgentTaskPayload(
      R"({"taskId":"t1","agentName":"Codex","ttlSeconds":90})");
  EXPECT_TRUE(full.valid);
  EXPECT_EQ("t1", full.task_id);
  EXPECT_EQ("Codex", full.agent_name);
  EXPECT_EQ(90.0, full.ttl_seconds);
  const AgentTaskPayload bare = ReadAgentTaskPayload(R"({"taskId":"t2"})");
  EXPECT_TRUE(bare.valid);
  EXPECT_EQ("", bare.agent_name);
  EXPECT_FALSE(bare.ttl_seconds.has_value());
  EXPECT_FALSE(ReadAgentTaskPayload("{}").valid);
  EXPECT_FALSE(ReadAgentTaskPayload(R"({"taskId":7})").valid);
  EXPECT_FALSE(ReadAgentTaskPayload("nope").valid);
  // Optional fields of another type are absent (Mac's `as?`).
  const AgentTaskPayload odd = ReadAgentTaskPayload(
      R"({"taskId":"t3","agentName":5,"ttlSeconds":"60"})");
  EXPECT_TRUE(odd.valid);
  EXPECT_EQ("", odd.agent_name);
  EXPECT_FALSE(odd.ttl_seconds.has_value());
}

// Mac AgentSpaceRouter.swift:331-345.
TEST(AgentJsonTest, ACursorPayloadNeedsATaskIdAndTwoNumbers) {
  const AgentCursorPayload ok =
      ReadAgentCursorPayload(R"({"taskId":"t1","x":12.5,"y":40})");
  EXPECT_TRUE(ok.valid);
  EXPECT_EQ("t1", ok.task_id);
  EXPECT_EQ(12.5, ok.x);
  EXPECT_EQ(40.0, ok.y);
  // tabId is accepted, whatever it is, and unused (:339).
  EXPECT_TRUE(
      ReadAgentCursorPayload(R"({"taskId":"t1","x":1,"y":2,"tabId":"x"})")
          .valid);
  EXPECT_FALSE(ReadAgentCursorPayload(R"({"taskId":"t1","x":1})").valid);
  EXPECT_FALSE(ReadAgentCursorPayload(R"({"taskId":"t1","y":1})").valid);
  EXPECT_FALSE(
      ReadAgentCursorPayload(R"({"taskId":"t1","x":"1","y":2})").valid);
  EXPECT_FALSE(
      ReadAgentCursorPayload(R"({"taskId":"t1","x":null,"y":2})").valid);
  EXPECT_FALSE(ReadAgentCursorPayload(R"({"x":1,"y":2})").valid);
  EXPECT_FALSE(ReadAgentCursorPayload(R"({"taskId":3,"x":1,"y":2})").valid);
  EXPECT_FALSE(ReadAgentCursorPayload("[1,2]").valid);
  EXPECT_FALSE(ReadAgentCursorPayload("nope").valid);
}

// Mac :347-372.
TEST(AgentJsonTest, AnEffectPayloadNeedsAKindOfTheThree) {
  for (const char* kind : {"click", "type", "scroll"}) {
    const AgentEffectPayload effect = ReadAgentEffectPayload(
        std::string(R"({"taskId":"t1","kind":")") + kind + "\"}");
    EXPECT_TRUE(effect.valid) << kind;
    EXPECT_EQ(kind, effect.kind);
    EXPECT_FALSE(effect.x.has_value());
    EXPECT_FALSE(effect.w.has_value());
    EXPECT_FALSE(effect.dy.has_value());
  }
  EXPECT_FALSE(ReadAgentEffectPayload(R"({"taskId":"t1"})").valid);
  EXPECT_FALSE(
      ReadAgentEffectPayload(R"({"taskId":"t1","kind":"swipe"})").valid);
  EXPECT_FALSE(ReadAgentEffectPayload(R"({"taskId":"t1","kind":4})").valid);
  EXPECT_FALSE(ReadAgentEffectPayload(R"({"kind":"click"})").valid);
  EXPECT_FALSE(ReadAgentEffectPayload("nope").valid);
}

TEST(AgentJsonTest, AnEffectsPointAndSizeNeedBothOfTheirNumbers) {
  const AgentEffectPayload full = ReadAgentEffectPayload(
      R"({"taskId":"t","kind":"type","x":1,"y":2,"w":30,"h":4,"dy":-5.5})");
  ASSERT_TRUE(full.valid);
  EXPECT_EQ(1.0, full.x);
  EXPECT_EQ(2.0, full.y);
  EXPECT_EQ(30.0, full.w);
  EXPECT_EQ(4.0, full.h);
  EXPECT_EQ(-5.5, full.dy);
  // Half a point, half a size: neither (Mac :357-364).
  const AgentEffectPayload half =
      ReadAgentEffectPayload(R"({"taskId":"t","kind":"click","x":1,"w":30})");
  ASSERT_TRUE(half.valid);
  EXPECT_FALSE(half.x.has_value());
  EXPECT_FALSE(half.y.has_value());
  EXPECT_FALSE(half.w.has_value());
  EXPECT_FALSE(half.h.has_value());
  // A field of another type is absent (Mac's `as?`).
  const AgentEffectPayload odd = ReadAgentEffectPayload(
      R"({"taskId":"t","kind":"scroll","x":"1","y":2,"dy":"3"})");
  ASSERT_TRUE(odd.valid);
  EXPECT_FALSE(odd.x.has_value());
  EXPECT_FALSE(odd.dy.has_value());
}

TEST(AgentJsonTest, TheCreateAnswerNamesTheSpaceTheWindowAndTheOwner) {
  AgentTask task;
  task.task_id = "t";
  task.space_id = "agentspace-3";
  task.window = 7;
  EXPECT_EQ(R"({"ownership":"agent","spaceId":"agentspace-3","windowId":7})",
            AgentCreateAnswerJson(task));
  task.ownership = AgentOwnership::kUser;
  EXPECT_EQ(R"({"ownership":"user","spaceId":"agentspace-3","windowId":7})",
            AgentCreateAnswerJson(task));
}

TEST(AgentJsonTest, TheListHasEveryTaskAndNoTranscript) {
  AgentTask driving;
  driving.task_id = "a";
  driving.space_id = "agentspace-1";
  driving.number = 1;
  driving.window = 7;
  driving.agent_name = "Codex";
  driving.status = "running";
  driving.deadline_ms = 100'600;  // 100.6 s from now: rounds to 101.
  AgentTask held = driving;
  held.task_id = "b";
  held.space_id = "agentspace-2";
  held.number = 2;
  held.window = 0;
  held.status = "starting";
  held.ownership = AgentOwnership::kUser;
  held.deadline_ms = 0;
  EXPECT_EQ(
      R"({"tasks":[{"agentName":"Codex","caption":"",)"
      R"("keepAliveRemainingSeconds":101,"number":1,"ownership":"agent",)"
      R"("pendingUserMessages":0,"persistent":false,)"
      R"("spaceId":"agentspace-1","status":"running","taskId":"a",)"
      R"("windowId":7},)"
      R"({"agentName":"Codex","caption":"","keepAliveRemainingSeconds":null,)"
      R"("number":2,"ownership":"user","pendingUserMessages":0,)"
      R"("persistent":false,"spaceId":"agentspace-2","status":"starting",)"
      R"("taskId":"b","windowId":0}],"transcriptMirror":false})",
      AgentTaskListJson({driving, held}, 0));
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})",
            AgentTaskListJson({}, 0));
}

TEST(AgentJsonTest, AnOverdueTaskHasNoSecondsLeft) {
  AgentTask late;
  late.deadline_ms = 1000;
  EXPECT_NE(
      std::string::npos,
      AgentTaskListJson({late}, 5000).find(R"("keepAliveRemainingSeconds":0)"));
}

TEST(AgentVerbsTest, ThroughTheEnvelopeAnUnknownVerbAnswersOnBothWires) {
  const auto dispatch = [](const std::string& type,
                           const std::string& payload) {
    return DispatchAgentVerb(type, payload, Admitted(1));
  };
  EXPECT_EQ(
      R"({"id":1,"responseJson":"{\"error\":\"unknown_verb\",\"ok\":false}"})",
      AnswerControlMessage(R"({"id":1,"type":"tabs.list"})", 1, dispatch));
  EXPECT_EQ(
      R"({"error":{"code":"unknown_verb","message":"no verb named `tabs.list`"},)"
      R"("id":1,"ok":false})",
      AnswerControlMessage(R"({"id":1,"type":"tabs.list"})", 2, dispatch));
}

}  // namespace
}  // namespace phi_client
