// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/secret_service_store.h"

#include <dlfcn.h>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "client/secret_store.h"
#include "client/store/file_secret_store.h"

namespace phi_client {

namespace {

// libdbus-1's stable C ABI (dbus-protocol.h, dbus-message.h, dbus-bus.h,
// dbus-connection.h), declared here so that no D-Bus header or library is
// needed to build. The opaque structs are over-allocated.
constexpr int kTypeArray = 'a';
constexpr int kTypeBoolean = 'b';
constexpr int kTypeByte = 'y';
constexpr int kTypeDictEntry =
    'e';  // DBUS_TYPE_DICT_ENTRY ('{' is only its signature)
constexpr int kTypeObjectPath = 'o';
constexpr int kTypeString = 's';
constexpr int kTypeStruct =
    'r';  // DBUS_TYPE_STRUCT ('(' is only its signature)
constexpr int kTypeVariant = 'v';
constexpr int kMessageTypeError = 3;
constexpr int kBusSession = 0;

struct DBusError {
  const char* name;
  const char* message;
  unsigned bits;
  void* padding;
  char spare[32];
};
struct DBusIter {
  alignas(8) char opaque[160];
};
using Message = void;
using Connection = void;

struct Dbus {
  int (*threads_init_default)();
  void (*error_init)(DBusError*);
  void (*error_free)(DBusError*);
  int (*error_is_set)(const DBusError*);
  Connection* (*bus_get_private)(int, DBusError*);
  Connection* (*open_private)(const char*, DBusError*);
  int (*bus_register)(Connection*, DBusError*);
  void (*set_exit_on_disconnect)(Connection*, int);
  int (*get_is_connected)(Connection*);
  void (*connection_close)(Connection*);
  void (*connection_unref)(Connection*);
  Message* (*new_method_call)(const char*,
                              const char*,
                              const char*,
                              const char*);
  Message* (*send_and_block)(Connection*, Message*, int, DBusError*);
  int (*message_get_type)(Message*);
  void (*message_unref)(Message*);
  void (*init_append)(Message*, DBusIter*);
  int (*append_basic)(DBusIter*, int, const void*);
  int (*open_container)(DBusIter*, int, const char*, DBusIter*);
  int (*close_container)(DBusIter*, DBusIter*);
  int (*append_fixed_array)(DBusIter*, int, const void*, int);
  int (*iter_init)(Message*, DBusIter*);
  int (*iter_get_arg_type)(DBusIter*);
  void (*iter_get_basic)(DBusIter*, void*);
  int (*iter_next)(DBusIter*);
  void (*iter_recurse)(DBusIter*, DBusIter*);
  void (*iter_get_fixed_array)(DBusIter*, void*, int*);
};

std::shared_ptr<const Dbus> LoadDbus(const std::vector<std::string>& sonames,
                                     std::string* error) {
  static std::mutex mutex;
  static std::map<std::string, std::shared_ptr<const Dbus>> cache;
  std::lock_guard<std::mutex> lock(mutex);
  std::string reasons;
  for (const std::string& soname : sonames) {
    auto found = cache.find(soname);
    if (found != cache.end()) {
      return found->second;
    }
    void* handle = dlopen(soname.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
      const char* message = dlerror();
      reasons +=
          soname + ": " + (message ? message : "cannot be opened") + "; ";
      continue;
    }
    auto api = std::make_shared<Dbus>();
    const char* missing = nullptr;
    auto find = [&](auto* field, const char* name) {
      void* symbol = dlsym(handle, name);
      *field =
          reinterpret_cast<std::remove_reference_t<decltype(*field)>>(symbol);
      if (!symbol && !missing) {
        missing = name;
      }
    };
    find(&api->threads_init_default, "dbus_threads_init_default");
    find(&api->error_init, "dbus_error_init");
    find(&api->error_free, "dbus_error_free");
    find(&api->error_is_set, "dbus_error_is_set");
    find(&api->bus_get_private, "dbus_bus_get_private");
    find(&api->open_private, "dbus_connection_open_private");
    find(&api->bus_register, "dbus_bus_register");
    find(&api->set_exit_on_disconnect,
         "dbus_connection_set_exit_on_disconnect");
    find(&api->get_is_connected, "dbus_connection_get_is_connected");
    find(&api->connection_close, "dbus_connection_close");
    find(&api->connection_unref, "dbus_connection_unref");
    find(&api->new_method_call, "dbus_message_new_method_call");
    find(&api->send_and_block, "dbus_connection_send_with_reply_and_block");
    find(&api->message_get_type, "dbus_message_get_type");
    find(&api->message_unref, "dbus_message_unref");
    find(&api->init_append, "dbus_message_iter_init_append");
    find(&api->append_basic, "dbus_message_iter_append_basic");
    find(&api->open_container, "dbus_message_iter_open_container");
    find(&api->close_container, "dbus_message_iter_close_container");
    find(&api->append_fixed_array, "dbus_message_iter_append_fixed_array");
    find(&api->iter_init, "dbus_message_iter_init");
    find(&api->iter_get_arg_type, "dbus_message_iter_get_arg_type");
    find(&api->iter_get_basic, "dbus_message_iter_get_basic");
    find(&api->iter_next, "dbus_message_iter_next");
    find(&api->iter_recurse, "dbus_message_iter_recurse");
    find(&api->iter_get_fixed_array, "dbus_message_iter_get_fixed_array");
    if (missing) {
      reasons += soname + ": has no " + missing + "; ";
      dlclose(handle);
      continue;
    }
    // Safe to repeat; before any connection. False: out of memory, and the
    // library must not be used from several threads.
    if (!api->threads_init_default()) {
      reasons += soname + ": dbus_threads_init_default failed; ";
      dlclose(handle);
      continue;
    }
    cache[soname] = api;
    return api;
  }
  if (error) {
    *error = reasons.empty() ? "no library names to try" : reasons;
  }
  return nullptr;
}

constexpr char kService[] = "org.freedesktop.secrets";
constexpr char kServicePath[] = "/org/freedesktop/secrets";
constexpr char kServiceIface[] = "org.freedesktop.Secret.Service";
constexpr char kCollectionIface[] = "org.freedesktop.Secret.Collection";
constexpr char kItemIface[] = "org.freedesktop.Secret.Item";
constexpr char kSessionIface[] = "org.freedesktop.Secret.Session";
constexpr char kPromptIface[] = "org.freedesktop.Secret.Prompt";
constexpr char kPropertiesIface[] = "org.freedesktop.DBus.Properties";
constexpr char kNoObject[] = "/";

std::string ReasonFor(const std::string& error_name,
                      const std::string& message) {
  if (error_name == "org.freedesktop.DBus.Error.ServiceUnknown" ||
      error_name == "org.freedesktop.DBus.Error.NameHasNoOwner") {
    return "no Secret Service on the session bus";
  }
  if (error_name == "org.freedesktop.DBus.Error.NoReply" ||
      error_name == "org.freedesktop.DBus.Error.Timeout" ||
      error_name == "org.freedesktop.DBus.Error.TimedOut") {
    return "the Secret Service did not answer in time";
  }
  return error_name + ": " + message;
}

}  // namespace

struct SecretServiceStore::Impl {
  explicit Impl(SecretServiceOptions o) : options(std::move(o)) {
    api = LoadDbus(options.sonames, &load_error);
  }
  ~Impl() { Disconnect(); }

  // Everything below is called with `mutex` held.

  void Disconnect() {
    if (connection) {
      api->connection_close(connection);
      api->connection_unref(connection);
      connection = nullptr;
    }
  }

  bool Connect(std::string* why) {
    if (!api) {
      *why = "libdbus-1 is not available: " + load_error;
      return false;
    }
    if (connection && api->get_is_connected(connection)) {
      return true;
    }
    Disconnect();
    DBusError error;
    api->error_init(&error);
    Connection* c = nullptr;
    if (options.bus_address.empty()) {
      c = api->bus_get_private(kBusSession, &error);
    } else {
      c = api->open_private(options.bus_address.c_str(), &error);
      if (c && !api->bus_register(c, &error)) {
        api->connection_close(c);
        api->connection_unref(c);
        c = nullptr;
      }
    }
    if (!c) {
      *why = "no session bus: " +
             std::string(api->error_is_set(&error) && error.message
                             ? error.message
                             : "cannot connect");
      api->error_free(&error);
      return false;
    }
    api->error_free(&error);
    // The default is to exit() the whole process when the bus goes away.
    api->set_exit_on_disconnect(c, 0);
    connection = c;
    return true;
  }

  // A method call under construction. Every appender takes the iterator of
  // the container it appends to.
  struct Call {
    Call(Impl* owner, const char* path, const char* iface, const char* method)
        : impl(owner) {
      // Null for a path or name libdbus finds invalid (the service supplies
      // some of them) and when out of memory: every append is then a no-op
      // and Send refuses the call.
      message = impl->api->new_method_call(kService, path, iface, method);
      ok = message != nullptr;
      if (message) {
        impl->api->init_append(message, &args);
      }
    }
    ~Call() {
      if (message) {
        impl->api->message_unref(message);
      }
    }
    Call(const Call&) = delete;
    Call& operator=(const Call&) = delete;

    // The libdbus appenders, which fail on out of memory: the first failure
    // makes the rest no-ops and the call is not sent.
    void Basic(DBusIter* where, int type, const void* value) {
      ok = ok && impl->api->append_basic(where, type, value);
    }
    bool Open(DBusIter* parent,
              int type,
              const char* signature,
              DBusIter* child) {
      ok = ok && impl->api->open_container(parent, type, signature, child);
      return ok;
    }
    void Shut(DBusIter* parent, DBusIter* child) {
      ok = ok && impl->api->close_container(parent, child);
    }

    // append_basic takes a pointer to the value: here, to a char pointer.
    void String(DBusIter* where, const char* s) {
      Basic(where, kTypeString, reinterpret_cast<const void*>(&s));
    }
    void Path(DBusIter* where, const std::string& p) {
      const char* s = p.c_str();
      Basic(where, kTypeObjectPath, reinterpret_cast<const void*>(&s));
    }
    void Bool(DBusIter* where, bool b) {
      int v = b ? 1 : 0;
      Basic(where, kTypeBoolean, &v);
    }
    // a{ss}
    void Attributes(DBusIter* where,
                    const std::map<std::string, std::string>& attrs) {
      DBusIter array;
      if (!Open(where, kTypeArray, "{ss}", &array)) {
        return;
      }
      for (const auto& [k, v] : attrs) {
        DBusIter entry;
        if (!Open(&array, kTypeDictEntry, nullptr, &entry)) {
          return;
        }
        String(&entry, k.c_str());
        String(&entry, v.c_str());
        Shut(&array, &entry);
      }
      Shut(where, &array);
    }
    // ay
    void Bytes(DBusIter* where, const std::string& data) {
      Bytes(where,
            std::span<const uint8_t>(
                reinterpret_cast<const uint8_t*>(data.data()), data.size()));
    }
    void Bytes(DBusIter* where, std::span<const uint8_t> data) {
      DBusIter array;
      if (!Open(where, kTypeArray, "y", &array)) {
        return;
      }
      // libdbus copies from *p; an empty array still gets a valid pointer.
      static constexpr uint8_t kNone = 0;
      const uint8_t* p = data.empty() ? &kNone : data.data();
      ok = ok && impl->api->append_fixed_array(
                     &array, kTypeByte, reinterpret_cast<const void*>(&p),
                     static_cast<int>(data.size()));
      Shut(where, &array);
    }

    Impl* impl;
    Message* message = nullptr;
    DBusIter args;
    bool ok = true;
  };

  // The reply of a call; its iterator is at the first argument.
  struct Reply {
    Reply() = default;
    Reply(const Reply&) = delete;
    Reply& operator=(const Reply&) = delete;
    ~Reply() {
      if (message) {
        impl->api->message_unref(message);
      }
    }
    Impl* impl = nullptr;
    Message* message = nullptr;
    DBusIter iter;
  };

  // Sends and waits. False, with `why`, when there is no reply or it is an
  // error.
  bool Send(Call& call,
            Reply* reply,
            std::string* why,
            bool expects_arguments = true) {
    if (!call.message || !call.ok) {
      *why = "out of memory";
      return false;
    }
    DBusError error;
    api->error_init(&error);
    Message* m = api->send_and_block(connection, call.message,
                                     options.call_timeout_ms, &error);
    if (!m) {
      *why = ReasonFor(error.name ? error.name : "",
                       error.message ? error.message : "");
      api->error_free(&error);
      return false;
    }
    api->error_free(&error);
    if (api->message_get_type(m) == kMessageTypeError) {
      api->message_unref(m);
      *why = "the Secret Service answered with an error";
      return false;
    }
    reply->impl = this;
    reply->message = m;
    // An iterator that was never initialised is not an empty one: a reply
    // without arguments where some are expected is refused here, so no
    // reader below meets one.
    if (!api->iter_init(m, &reply->iter) && expects_arguments) {
      *why = "the Secret Service answered without arguments";
      return false;
    }
    return true;
  }

  bool ReadString(DBusIter* it, int type, std::string* out) {
    if (api->iter_get_arg_type(it) != type) {
      return false;
    }
    const char* s = nullptr;
    api->iter_get_basic(it, reinterpret_cast<void*>(&s));
    *out = s ? s : "";
    return true;
  }

  // True when the reply has no argument after the one just read: a reply
  // with more than the contract has is as wrong as one with fewer.
  bool AtEnd(Reply& reply) { return !api->iter_next(&reply.iter); }

  // True when the calling thread is the one that must not block.
  bool OnRefusedThread(std::string* why) const {
    if (options.refuse_thread != std::thread::id() &&
        options.refuse_thread == std::this_thread::get_id()) {
      *why = "called on the thread that must not block (the UI thread)";
      return true;
    }
    return false;
  }

  // Opens a plain session; `*path` is its object path.
  bool OpenSession(std::string* path, std::string* why) {
    if (!Connect(why)) {
      return false;
    }
    Call call(this, kServicePath, kServiceIface, "OpenSession");
    call.String(&call.args, "plain");
    DBusIter variant;
    if (call.Open(&call.args, kTypeVariant, "s", &variant)) {
      call.String(&variant, "");
      call.Shut(&call.args, &variant);
    }
    Reply reply;
    if (!Send(call, &reply, why)) {
      return false;
    }
    // (output variant, session path)
    if (!api->iter_next(&reply.iter) ||
        !ReadString(&reply.iter, kTypeObjectPath, path) || *path == kNoObject ||
        !AtEnd(reply)) {
      *why = "the Secret Service gave no session";
      return false;
    }
    return true;
  }

  void CloseSession(const std::string& path) {
    std::string ignored;
    Call call(this, path.c_str(), kSessionIface, "Close");
    Reply reply;
    Send(call, &reply, &ignored, false);
  }

  // Withdraws a prompt the service raised for a call that was refused, so
  // that the user cannot accept it later and make the call happen after all.
  void DismissPrompt(const std::string& path) {
    if (path.empty() || path == kNoObject) {
      return;
    }
    std::string ignored;
    Call call(this, path.c_str(), kPromptIface, "Dismiss");
    Reply reply;
    Send(call, &reply, &ignored, false);
  }

  // The default collection's path, which must exist and be unlocked.
  bool DefaultCollection(std::string* path, std::string* why) {
    {
      Call call(this, kServicePath, kServiceIface, "ReadAlias");
      call.String(&call.args, "default");
      Reply reply;
      if (!Send(call, &reply, why)) {
        return false;
      }
      if (!ReadString(&reply.iter, kTypeObjectPath, path) ||
          *path == kNoObject || !AtEnd(reply)) {
        *why = "the Secret Service has no default collection";
        return false;
      }
    }
    Call call(this, path->c_str(), kPropertiesIface, "Get");
    call.String(&call.args, kCollectionIface);
    call.String(&call.args, "Locked");
    Reply reply;
    if (!Send(call, &reply, why)) {
      return false;
    }
    if (api->iter_get_arg_type(&reply.iter) != kTypeVariant) {
      *why = "the Secret Service gave no lock state";
      return false;
    }
    DBusIter inner;
    api->iter_recurse(&reply.iter, &inner);
    int locked = 1;  // Unknown counts as locked.
    if (api->iter_get_arg_type(&inner) == kTypeBoolean) {
      api->iter_get_basic(&inner, &locked);
    }
    if (!AtEnd(reply)) {
      *why = "the Secret Service gave an unexpected lock state";
      return false;
    }
    if (locked) {
      *why = "the default keyring is locked";
      return false;
    }
    return true;
  }

  std::map<std::string, std::string> AttributesOf(
      const std::string& name) const {
    std::map<std::string, std::string> attributes = {
        {"application", options.application}, {"name", name}};
    if (!options.user_data_scope.empty()) {
      attributes["user_data_dir"] = options.user_data_scope;
    }
    return attributes;
  }

  bool Search(const std::string& collection,
              const std::string& name,
              std::vector<std::string>* items,
              std::string* why) {
    Call call(this, collection.c_str(), kCollectionIface, "SearchItems");
    call.Attributes(&call.args, AttributesOf(name));
    Reply reply;
    if (!Send(call, &reply, why)) {
      return false;
    }
    if (api->iter_get_arg_type(&reply.iter) != kTypeArray) {
      *why = "the Secret Service gave no item list";
      return false;
    }
    DBusIter array;
    api->iter_recurse(&reply.iter, &array);
    // Every element is a path (an "as" reply fails the first test above or
    // here), and nothing follows the array.
    for (int type = api->iter_get_arg_type(&array); type != 0;
         type = api->iter_get_arg_type(&array)) {
      std::string path;
      if (!ReadString(&array, kTypeObjectPath, &path)) {
        *why = "the Secret Service gave an item list that is not paths";
        return false;
      }
      items->push_back(path);
      api->iter_next(&array);
    }
    if (!AtEnd(reply)) {
      *why = "the Secret Service gave more than an item list";
      return false;
    }
    return true;
  }

  // The steps shared by every operation: a session and the default
  // collection. `body` runs with both; the session is closed afterwards.
  template <typename Body>
  bool WithKeyring(std::string* why, Body body) {
    std::string session;
    if (!OpenSession(&session, why)) {
      return false;
    }
    std::string collection;
    bool ok = DefaultCollection(&collection, why) && body(session, collection);
    CloseSession(session);
    return ok;
  }

  KeyringProbe DoProbe() {
    KeyringProbe probe;
    probe.usable = WithKeyring(
        &probe.reason,
        [](const std::string&, const std::string&) { return true; });
    return probe;
  }

  bool DoSave(const std::string& name,
              const std::string& value,
              std::string* why) {
    return DoSaveBytes(
        name,
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(value.data()),
                                 value.size()),
        "text/plain", why);
  }

  bool DoSaveBytes(const std::string& name,
                   std::span<const uint8_t> value,
                   std::string_view content_type,
                   std::string* why) {
    if (value.empty() || value.size() > options.max_secret_bytes) {
      *why = "the secret is empty or too large to store";
      return false;
    }
    return WithKeyring(why, [&](const std::string& session,
                                const std::string& collection) {
      Call call(this, collection.c_str(), kCollectionIface, "CreateItem");
      // a{sv}: the label and the attributes.
      DBusIter props;
      call.Open(&call.args, kTypeArray, "{sv}", &props);
      auto entry = [&](const char* key, const char* signature, auto fill) {
        DBusIter e;
        DBusIter v;
        if (call.Open(&props, kTypeDictEntry, nullptr, &e)) {
          call.String(&e, key);
          if (call.Open(&e, kTypeVariant, signature, &v)) {
            fill(&v);
            call.Shut(&e, &v);
          }
          call.Shut(&props, &e);
        }
      };
      const std::string label = "Phi Browser: " + name;
      entry("org.freedesktop.Secret.Item.Label", "s",
            [&](DBusIter* v) { call.String(v, label.c_str()); });
      entry("org.freedesktop.Secret.Item.Attributes", "a{ss}",
            [&](DBusIter* v) { call.Attributes(v, AttributesOf(name)); });
      call.Shut(&call.args, &props);
      // (session, parameters, value, content type)
      DBusIter secret;
      call.Open(&call.args, kTypeStruct, nullptr, &secret);
      call.Path(&secret, session);
      call.Bytes(&secret, std::span<const uint8_t>());
      call.Bytes(&secret, value);
      const std::string type(content_type);
      call.String(&secret, type.c_str());
      call.Shut(&call.args, &secret);
      call.Bool(&call.args, true);  // Replace the item with these attributes.
      Reply reply;
      if (!Send(call, &reply, why)) {
        return false;
      }
      // (item, prompt): a prompt means the service wants the user.
      std::string item;
      std::string prompt;
      if (!ReadString(&reply.iter, kTypeObjectPath, &item) ||
          !api->iter_next(&reply.iter) ||
          !ReadString(&reply.iter, kTypeObjectPath, &prompt) || !AtEnd(reply)) {
        *why = "the Secret Service gave no item";
        return false;
      }
      if (prompt != kNoObject || item == kNoObject) {
        DismissPrompt(prompt);  // Else it could still be accepted later.
        *why = "the Secret Service asked for a prompt";
        return false;
      }
      return true;
    });
  }

  // Reads the (session, parameters, value, content type) struct of a
  // GetSecret reply with every member's type and the end checked, and
  // `*value` the secret, which points into the reply. False, with `why`,
  // on anything else.
  bool ReadSecretBytes(Reply& reply,
                       std::span<const uint8_t>* value,
                       std::string* why) {
    if (api->iter_get_arg_type(&reply.iter) != kTypeStruct) {
      *why = "the Secret Service gave no secret";
      return false;
    }
    DBusIter secret;
    api->iter_recurse(&reply.iter, &secret);
    std::string ignored;
    // session path, parameters
    if (!ReadString(&secret, kTypeObjectPath, &ignored) ||
        !api->iter_next(&secret) ||
        api->iter_get_arg_type(&secret) != kTypeArray ||
        !api->iter_next(&secret)) {
      *why = "the Secret Service gave a secret of the wrong shape";
      return false;
    }
    // the value
    if (api->iter_get_arg_type(&secret) != kTypeArray) {
      *why = "the Secret Service gave a secret of the wrong shape";
      return false;
    }
    DBusIter bytes;
    api->iter_recurse(&secret, &bytes);
    const char* data = nullptr;
    int length = 0;
    const int element = api->iter_get_arg_type(&bytes);
    if (element == kTypeByte) {
      api->iter_get_fixed_array(&bytes, reinterpret_cast<void*>(&data),
                                &length);
    } else if (element != 0) {
      *why = "the Secret Service gave a secret that is not bytes";
      return false;
    }
    // content type, then nothing more in the struct or the reply
    if (!api->iter_next(&secret) ||
        api->iter_get_arg_type(&secret) != kTypeString ||
        api->iter_next(&secret) || !AtEnd(reply)) {
      *why = "the Secret Service gave a secret of the wrong shape";
      return false;
    }
    if (length < 0 || static_cast<size_t>(length) > options.max_secret_bytes) {
      *why = "the Secret Service gave a secret that is too large";
      return false;
    }
    *value =
        data ? std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(data),
                                        static_cast<size_t>(length))
             : std::span<const uint8_t>();
    return true;
  }

  // As ReadSecretBytes, with `*value` a copy.
  bool ReadSecret(Reply& reply, std::string* value, std::string* why) {
    std::span<const uint8_t> bytes;
    if (!ReadSecretBytes(reply, &bytes, why)) {
      return false;
    }
    value->assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
  }

  LoadResult DoLoad(const std::string& name) {
    LoadResult result;
    std::string why;
    bool found_nothing = false;
    const bool ok = WithKeyring(&why, [&](const std::string& session,
                                          const std::string& collection) {
      std::vector<std::string> items;
      if (!Search(collection, name, &items, &why)) {
        return false;
      }
      if (items.empty()) {
        found_nothing = true;
        return true;
      }
      Call call(this, items[0].c_str(), kItemIface, "GetSecret");
      call.Path(&call.args, session);
      Reply reply;
      return Send(call, &reply, &why) && ReadSecret(reply, &result.value, &why);
    });
    if (!ok) {
      result.status = LoadStatus::kError;
      result.value.clear();
      result.reason = why;
    } else if (found_nothing) {
      result.status = LoadStatus::kAbsent;
    } else if (result.value.empty()) {
      result.status = LoadStatus::kAbsent;
      result.reason = "the item's secret is empty";
    } else {
      result.status = LoadStatus::kFound;
    }
    return result;
  }

  // As DoLoad, with the secret given to `use` while the reply holds it and
  // an empty secret found.
  LoadStatus DoLoadBytes(
      const std::string& name,
      const std::function<void(std::span<const uint8_t>)>& use,
      std::string* why) {
    bool found_nothing = false;
    const bool ok = WithKeyring(why, [&](const std::string& session,
                                         const std::string& collection) {
      std::vector<std::string> items;
      if (!Search(collection, name, &items, why)) {
        return false;
      }
      if (items.empty()) {
        found_nothing = true;
        return true;
      }
      Call call(this, items[0].c_str(), kItemIface, "GetSecret");
      call.Path(&call.args, session);
      Reply reply;
      std::span<const uint8_t> secret;
      if (!Send(call, &reply, why) || !ReadSecretBytes(reply, &secret, why)) {
        return false;
      }
      use(secret);
      return true;
    });
    if (!ok) {
      return LoadStatus::kError;
    }
    return found_nothing ? LoadStatus::kAbsent : LoadStatus::kFound;
  }

  bool DoRemove(const std::string& name, std::string* why) {
    return WithKeyring(
        why, [&](const std::string&, const std::string& collection) {
          std::vector<std::string> items;
          if (!Search(collection, name, &items, why)) {
            return false;
          }
          for (const std::string& item : items) {
            Call call(this, item.c_str(), kItemIface, "Delete");
            Reply reply;
            if (!Send(call, &reply, why)) {
              return false;
            }
            std::string prompt;
            if (!ReadString(&reply.iter, kTypeObjectPath, &prompt) ||
                !AtEnd(reply) || prompt != kNoObject) {
              DismissPrompt(prompt);
              *why = "the Secret Service asked for a prompt";
              return false;
            }
          }
          return true;
        });
  }

  SecretServiceOptions options;
  std::shared_ptr<const Dbus> api;
  std::string load_error;
  std::mutex mutex;
  Connection* connection = nullptr;
};

SecretServiceStore::SecretServiceStore(SecretServiceOptions options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}
SecretServiceStore::~SecretServiceStore() = default;

KeyringProbe SecretServiceStore::Probe() {
  KeyringProbe probe;
  if (impl_->OnRefusedThread(&probe.reason)) {
    return probe;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoProbe();
}

bool SecretServiceStore::Save(const std::string& name,
                              const std::string& value) {
  std::string why;
  if (impl_->OnRefusedThread(&why)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoSave(name, value, &why);
}

LoadResult SecretServiceStore::LoadDetailed(const std::string& name) {
  LoadResult refused;
  if (impl_->OnRefusedThread(&refused.reason)) {
    return refused;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoLoad(name);
}

std::optional<std::string> SecretServiceStore::Load(const std::string& name) {
  LoadResult result = LoadDetailed(name);
  if (result.status != LoadStatus::kFound) {
    return std::nullopt;
  }
  return std::move(result.value);
}

bool SecretServiceStore::Remove(const std::string& name) {
  std::string why;
  if (impl_->OnRefusedThread(&why)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoRemove(name, &why);
}

LoadStatus SecretServiceStore::LoadBytes(
    const std::string& name,
    const std::function<void(std::span<const uint8_t>)>& use,
    std::string* why) {
  std::string reason;
  std::string* out = why ? why : &reason;
  if (impl_->OnRefusedThread(out)) {
    return LoadStatus::kError;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoLoadBytes(name, use, out);
}

bool SecretServiceStore::SaveBytes(const std::string& name,
                                   std::span<const uint8_t> value,
                                   std::string_view content_type,
                                   std::string* why) {
  std::string reason;
  std::string* out = why ? why : &reason;
  if (impl_->OnRefusedThread(out)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->DoSaveBytes(name, value, content_type, out);
}

TokenStoreChoice OpenTokenStore(std::string_view lsb_release,
                                const std::string& cryptohome_dir,
                                SecretServiceOptions keyring_options) {
  TokenStoreChoice choice;
  if (IsFydeOs(lsb_release)) {
    choice.storage = TokenStorage::kCryptohome;
    choice.store = NewFileSecretStore(cryptohome_dir);
    choice.why = "FydeOS: the user data directory is protected by cryptohome";
    return choice;
  }
  auto keyring =
      std::make_unique<SecretServiceStore>(std::move(keyring_options));
  KeyringProbe probe = keyring->Probe();
  if (!probe.usable) {
    choice.why = "no usable keyring: " + probe.reason;
    return choice;
  }
  choice.storage = TokenStorage::kKeyring;
  choice.store = std::move(keyring);
  choice.why = "a keyring is usable";
  return choice;
}

}  // namespace phi_client
