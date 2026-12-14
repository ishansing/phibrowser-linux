// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_PAGE_DEVTOOLS_H_
#define CLIENT_TEST_FAKE_PAGE_DEVTOOLS_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_channel.h"

namespace phi_client {

// The framework's DevTools calls as the agent page theme makes them on the
// UI thread, recorded; the test raises the callbacks.
class FakePageDevTools : public AgentDevTools {
 public:
  uint64_t OpenSession(const char* target_id,
                       phi_framework::PhiDevToolsClient* client) override {
    opened.emplace_back(target_id ? target_id : "");
    if (refuse_open) {
      return 0;
    }
    const uint64_t id = next_++;
    clients_[id] = client;
    return id;
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    sent.emplace_back(session, std::string(json, length));
  }
  void CloseSession(uint64_t session) override {
    closed.push_back(session);
    clients_.erase(session);
  }
  bool DiscoveryJson(const char*, std::string*) override { return false; }
  void SetSessionScope(uint64_t session,
                       const int64_t* windows,
                       int count) override {
    scopes[session] = std::vector<int64_t>(windows, windows + count);
  }

  bool IsOpen(uint64_t session) const { return clients_.count(session) != 0; }
  std::set<uint64_t> OpenSessions() const {
    std::set<uint64_t> out;
    for (const auto& [id, client] : clients_) {
      out.insert(id);
    }
    return out;
  }
  // A message from the browser on `session`, as the UI thread delivers it.
  void Push(uint64_t session, const std::string& json) {
    if (clients_.count(session)) {
      clients_[session]->OnDevToolsMessage(session, json.data(), json.size());
    }
  }
  void CloseFromFramework(uint64_t session) {
    if (clients_.count(session)) {
      clients_[session]->OnDevToolsSessionClosed(session);
    }
  }
  // A page of the scoped Browser auto-attached as `child`.
  void Attach(uint64_t session,
              const std::string& child,
              const char* type = "page") {
    Push(session,
         std::string(R"({"method":"Target.attachedToTarget","params":)") +
             R"({"sessionId":")" + child + R"(","targetInfo":{"targetId":"T-)" +
             child + R"(","type":")" + type +
             R"("},"waitingForDebugger":false}})");
  }
  void Detach(uint64_t session, const std::string& child) {
    Push(session,
         R"({"method":"Target.detachedFromTarget","params":{"sessionId":")" +
             child + R"("}})");
  }
  // The answer to the message `index` of `sent` with the result `result`.
  void Answer(size_t index, const std::string& result = "{}") {
    const auto& [session, json] = sent.at(index);
    std::string reply =
        "{\"id\":" + std::to_string(IdOf(json)) + ",\"result\":" + result;
    const size_t child = json.find("\"sessionId\":\"");
    if (child != std::string::npos) {
      const size_t from = child + 13;
      reply += ",\"sessionId\":\"" +
               json.substr(from, json.find('"', from) - from) + "\"";
    }
    reply += "}";
    Push(session, reply);
  }
  static int IdOf(const std::string& json) {
    const size_t at = json.find("\"id\":");
    return at == std::string::npos ? -1 : std::stoi(json.substr(at + 5));
  }
  // `json` without its "id":N member, to compare.
  static std::string WithoutId(const std::string& json) {
    const size_t at = json.find("\"id\":");
    if (at == std::string::npos) {
      return json;
    }
    size_t end = json.find_first_of(",}", at);
    if (json[end] == ',') {
      ++end;
    }
    return json.substr(0, at) + json.substr(end);
  }
  // The messages sent on `session` since `from`, without their ids.
  std::vector<std::string> SentOn(uint64_t session, size_t from = 0) const {
    std::vector<std::string> out;
    for (size_t i = from; i < sent.size(); ++i) {
      if (sent[i].first == session) {
        out.push_back(WithoutId(sent[i].second));
      }
    }
    return out;
  }

  bool refuse_open = false;
  std::vector<std::string> opened;
  std::map<uint64_t, std::vector<int64_t>> scopes;
  std::vector<std::pair<uint64_t, std::string>> sent;
  std::vector<uint64_t> closed;

 private:
  uint64_t next_ = 1;
  std::map<uint64_t, phi_framework::PhiDevToolsClient*> clients_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_PAGE_DEVTOOLS_H_
