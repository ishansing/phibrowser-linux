#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""A fake org.freedesktop.secrets for the secret store's unit tests.

Usage: fake_secret_service.py [--locked] [--no-default] [--prompt]
       [--prompt-delete] [--hang] [--empty-replies] [--dismiss-file=PATH]

Run it on a private session bus (DBUS_SESSION_BUS_ADDRESS). It implements
the part of the Secret Service API (freedesktop.org Secret Service API 0.2,
"plain" sessions only) that the client uses: Service.OpenSession,
Service.ReadAlias, Collection.CreateItem / SearchItems / Locked,
Item.GetSecret / Delete, Session.Close. Prints "READY" when it owns the
name, exits when stdin reaches end of file.

  --locked      the default collection is locked
  --unlock-file=PATH  with --locked: unlocked once PATH exists
  --no-default  ReadAlias("default") answers "/" (no default collection)
  --prompt      CreateItem and Delete ask for a prompt (answer a path, not "/")
  --prompt-delete  only Delete asks for a prompt; items can be created
  --hang        every method waits 60 s before answering
  --delay=SECS  every method waits SECS seconds before answering
  --empty-replies  OpenSession and ReadAlias answer with no arguments
  --dismiss-file=PATH  Prompt.Dismiss appends a line to PATH
  --fail-create=N      the N-th CreateItem since the start (1 is the first)
                       fails with a D-Bus error and changes nothing
  --seed=NAME=VALUE    start with an item (application phi-browser, name NAME);
                       --seed-empty=NAME one whose secret is an empty array
  --hostile=MODE       a reply that breaks the contract, one of alias-type,
                       session-few, session-many, search-type, secret-path,
                       secret-short, secret-members, secret-big, secret-nostring,
                       secret-notbytes
"""

import os
import sys
import threading
import time

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

ARGS = set(sys.argv[1:])
COLLECTION = "/org/freedesktop/secrets/collection/login"
ALIAS = "/org/freedesktop/secrets/aliases/default"
SECRET = "(oayays)"


def locked():
    """--locked, until the file named by --unlock-file exists (the keyring is
    unlocked while the program runs)."""
    if "--locked" not in ARGS:
        return False
    for arg in ARGS:
        if arg.startswith("--unlock-file=") and os.path.exists(
                arg[len("--unlock-file="):]):
            return False
    return True


def fail_create_at():
    for arg in ARGS:
        if arg.startswith("--fail-create="):
            return int(arg[len("--fail-create="):])
    return 0


def maybe_hang():
    if "--hang" in ARGS:
        time.sleep(60)
    for arg in ARGS:
        if arg.startswith("--delay="):
            time.sleep(float(arg[len("--delay="):]))


class Session(dbus.service.Object):
    @dbus.service.method("org.freedesktop.Secret.Session")
    def Close(self):
        maybe_hang()
        self.remove_from_connection()


class Item(dbus.service.Object):
    def __init__(self, bus, path, collection, attributes, label, secret):
        super().__init__(bus, path)
        self.collection = collection
        self.attributes = attributes
        self.label = label
        self.secret = secret

    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature=SECRET)
    def GetSecret(self, session):
        maybe_hang()
        return (session, dbus.ByteArray(b""), dbus.ByteArray(self.secret[0]),
                self.secret[1])

    @dbus.service.method("org.freedesktop.Secret.Item", out_signature="o")
    def Delete(self):
        maybe_hang()
        if "--prompt" in ARGS or "--prompt-delete" in ARGS:
            return dbus.ObjectPath("/org/freedesktop/secrets/prompt/p1")
        self.collection.items.remove(self)
        self.remove_from_connection()
        return dbus.ObjectPath("/")


class Collection(dbus.service.Object):
    def __init__(self, bus, path):
        super().__init__(bus, path)
        self.bus = bus
        self.items = []
        self.counter = 0
        self.creates = 0

    @dbus.service.method("org.freedesktop.DBus.Properties",
                         in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        maybe_hang()
        if (interface, name) == ("org.freedesktop.Secret.Collection",
                                 "Locked"):
            return dbus.Boolean(locked())
        raise dbus.exceptions.DBusException(
            "no such property", name="org.freedesktop.DBus.Error.UnknownProperty")

    @dbus.service.method("org.freedesktop.Secret.Collection",
                         in_signature="a{ss}", out_signature="ao")
    def SearchItems(self, attributes):
        maybe_hang()
        return [dbus.ObjectPath(i._object_path) for i in self.items
                if all(i.attributes.get(k) == v
                       for k, v in attributes.items())]

    @dbus.service.method("org.freedesktop.Secret.Collection",
                         in_signature="a{sv}" + SECRET + "b",
                         out_signature="oo")
    def CreateItem(self, properties, secret, replace):
        maybe_hang()
        self.creates += 1
        if self.creates == fail_create_at():
            raise dbus.exceptions.DBusException(
                "refused", name="org.freedesktop.DBus.Error.Failed")
        if "--prompt" in ARGS or locked():
            return (dbus.ObjectPath("/"),
                    dbus.ObjectPath("/org/freedesktop/secrets/prompt/p1"))
        attributes = dict(properties["org.freedesktop.Secret.Item.Attributes"])
        label = str(properties["org.freedesktop.Secret.Item.Label"])
        if replace:
            for old in list(self.items):
                if old.attributes == attributes:
                    self.items.remove(old)
                    old.remove_from_connection()
        self.counter += 1
        item = ITEM_CLASSES.get(MODE, Item)(self.bus, "%s/%d" % (COLLECTION, self.counter), self,
                    attributes, label,
                    (bytes(secret[2]), str(secret[3])))
        self.items.append(item)
        return (dbus.ObjectPath(item._object_path), dbus.ObjectPath("/"))


class Prompt(dbus.service.Object):
    @dbus.service.method("org.freedesktop.Secret.Prompt")
    def Dismiss(self):
        for arg in ARGS:
            if arg.startswith("--dismiss-file="):
                with open(arg.split("=", 1)[1], "a") as f:
                    f.write("dismissed\n")


class EmptyService(dbus.service.Object):
    """Answers the two calls a client starts with with no arguments."""

    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="sv", out_signature="")
    def OpenSession(self, algorithm, value):
        pass

    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="s", out_signature="")
    def ReadAlias(self, name):
        pass


def hostile_mode():
    for arg in ARGS:
        if arg.startswith("--hostile="):
            return arg.split("=", 1)[1]
    return ""


MODE = hostile_mode()


class ItemPath(Item):
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature="o")
    def GetSecret(self, session):
        return dbus.ObjectPath("/org/freedesktop/secrets/session/s1")


class ItemShort(Item):
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature="(oay)")
    def GetSecret(self, session):
        return (session, dbus.ByteArray(b"x"))


class ItemMembers(Item):
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature="(ssss)")
    def GetSecret(self, session):
        return ("a", "b", "c", "d")


class ItemBig(Item):
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature=SECRET)
    def GetSecret(self, session):
        return (session, dbus.ByteArray(b""),
                dbus.ByteArray(b"x" * (2 * 1024 * 1024)), "text/plain")


class ItemNoString(Item):
    # The content type is an integer, not a string.
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature="(oayayu)")
    def GetSecret(self, session):
        return (session, dbus.ByteArray(b""), dbus.ByteArray(b"x"), 7)


class ItemNotBytes(Item):
    # The value is an array of strings, not of bytes.
    @dbus.service.method("org.freedesktop.Secret.Item", in_signature="o",
                         out_signature="(oayass)")
    def GetSecret(self, session):
        return (session, dbus.ByteArray(b""), ["abc"], "text/plain")


ITEM_CLASSES = {"secret-notbytes": ItemNotBytes, "secret-path": ItemPath, "secret-short": ItemShort,
                "secret-members": ItemMembers, "secret-big": ItemBig,
                "secret-nostring": ItemNoString}


class CollectionStrings(Collection):
    @dbus.service.method("org.freedesktop.Secret.Collection",
                         in_signature="a{ss}", out_signature="as")
    def SearchItems(self, attributes):
        return ["not", "paths"]


class ServiceAliasType(dbus.service.Object):
    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="sv", out_signature="vo")
    def OpenSession(self, algorithm, value):
        return (dbus.String(""), dbus.ObjectPath("/org/freedesktop/secrets/session/s1"))

    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="s", out_signature="s")
    def ReadAlias(self, name):
        return "/org/freedesktop/secrets/collection/login"


class Service(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, "/org/freedesktop/secrets")
        self.bus = bus
        self.sessions = 0

    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="sv", out_signature="vo")
    def OpenSession(self, algorithm, value):
        maybe_hang()
        if str(algorithm) != "plain":
            raise dbus.exceptions.DBusException(
                "unsupported", name="org.freedesktop.DBus.Error.NotSupported")
        self.sessions += 1
        path = "/org/freedesktop/secrets/session/s%d" % self.sessions
        Session(self.bus, path)
        return (dbus.String(""), dbus.ObjectPath(path))

    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="s", out_signature="o")
    def ReadAlias(self, name):
        maybe_hang()
        if str(name) == "default" and "--no-default" not in ARGS:
            return dbus.ObjectPath(COLLECTION)
        return dbus.ObjectPath("/")


class ServiceSessionFew(Service):
    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="sv", out_signature="v")
    def OpenSession(self, algorithm, value):
        return dbus.String("")


class ServiceSessionMany(Service):
    @dbus.service.method("org.freedesktop.Secret.Service",
                         in_signature="sv", out_signature="vos")
    def OpenSession(self, algorithm, value):
        return (dbus.String(""),
                dbus.ObjectPath("/org/freedesktop/secrets/session/s1"), "extra")


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = dbus.service.BusName("org.freedesktop.secrets", bus)
    services = {"alias-type": ServiceAliasType, "session-few": ServiceSessionFew,
                "session-many": ServiceSessionMany}
    if "--empty-replies" in ARGS:
        EmptyService(bus, "/org/freedesktop/secrets")
    elif MODE in ("alias-type",):
        ServiceAliasType(bus, "/org/freedesktop/secrets")
    elif MODE in services:
        services[MODE](bus)
    else:
        Service(bus)
    Prompt(bus, "/org/freedesktop/secrets/prompt/p1")
    collection = (CollectionStrings if MODE == "search-type" else Collection)(
        bus, COLLECTION)
    for arg in ARGS:
        if arg.startswith("--seed=") or arg.startswith("--seed-empty="):
            item_name, _, value = arg.split("=", 1)[1].partition("=")
            if arg.startswith("--seed-empty="):
                item_name, value = arg.split("=", 1)[1], ""
            collection.counter += 1
            item = ITEM_CLASSES.get(MODE, Item)(
                bus, "%s/%d" % (COLLECTION, collection.counter), collection,
                {"application": "phi-browser", "name": item_name}, item_name,
                (value.encode(), "text/plain"))
            collection.items.append(item)
    loop = GLib.MainLoop()

    def watch_stdin():
        sys.stdin.read()
        loop.quit()

    threading.Thread(target=watch_stdin, daemon=True).start()
    print("READY", flush=True)
    loop.run()
    del name, collection


if __name__ == "__main__":
    main()
