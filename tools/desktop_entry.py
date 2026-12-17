#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""The desktop entry and the icons a package carries, per channel.

entry_text(channel) is the text of <base name>.desktop. Its Exec holds
LAUNCHER_PLACEHOLDER where the launcher's absolute path goes: that path is
known only when install.sh installs the package, and install.sh fills it in.
The keys follow Chromium's template
(chrome/installer/linux/common/desktop.template); the names are the Mac
product names (Phi, Phi Canary). The base name is the launcher's
CHROME_DESKTOP without ".desktop"; it also names the icons and is the
StartupWMClass, as Chromium's own packages write it. MimeType: html, xhtml
and the http / https schemes, then one type per other Mac document type
(PhiBrowser-Info.plist CFBundleDocumentTypes), by the shared MIME
database's names, but no audio, video or plain text type (GNOME then
offered Phi as the Music and Video application; Chromium's template claims
none of them either), then the about and unknown schemes:
"xdg-settings set default-web-browser" asks for text/html and the
http, https, about and unknown schemes, and for each one our file lacks it
moves MimeType to the file's end, into the last Desktop Action group, and
sleeps 4 seconds (xdg-utils 1.1.3 fix_local_desktop_file); with all of
them listed it leaves the file as install.sh wrote it. Actions: Mac's two
Dock menu items, New Window and New Incognito Window, under the names
Chromium's template gives them; each
Exec is the main one without %U plus the switch that makes a second start
do what the Dock item does (--new-window, --incognito).

icons(channel) lists the icon files: their source under the repository
(tools/icons/) and their path under an icon theme directory (hicolor/...), the same path
in the package (under desktop/) and under ~/.local/share/icons.
"""

# One desktop file name per channel, so that two channels installed side by
# side do not share one (Chromium's own channels differ the same way,
# chrome/common/channel_info_posix.cc:129-141).
BASE_NAMES = {"canary": "phi-browser-canary", "release": "phi-browser"}
MENU_NAMES = {"canary": "Phi Canary", "release": "Phi"}
# install.sh names the placeholder and the icon sizes again (it runs alone).
LAUNCHER_PLACEHOLDER = "@@PHI_LAUNCHER@@"
# The package's directory of the entry and the icons.
PACKAGE_DIR = "desktop"
# The Phi icon files of the package, under the repository: one PNG per
# size and the scalable SVG. The package copies them as they are.
ICON_SOURCE_DIR = "tools/icons"
ICON_SIZES = (16, 24, 32, 48, 64, 96, 128, 256)

ENTRY = """\
[Desktop Entry]
Version=1.0
Name={name}
GenericName=Web Browser
Exec={placeholder} %U
StartupNotify=true
StartupWMClass={base}
Terminal=false
Icon={base}
Type=Application
Categories=Network;WebBrowser;
MimeType=text/html;application/xhtml+xml;x-scheme-handler/http;\
x-scheme-handler/https;image/png;application/pdf;image/gif;image/jpeg;\
application/x-mimearchive;image/svg+xml;image/webp;image/avif;\
x-scheme-handler/about;x-scheme-handler/unknown;
Actions=new-window;new-private-window;

[Desktop Action new-window]
Name=New Window
Exec={placeholder} --new-window

[Desktop Action new-private-window]
Name=New Incognito Window
Exec={placeholder} --incognito
"""


def base_name(channel):
    return BASE_NAMES[channel]


def entry_file_name(channel):
    return base_name(channel) + ".desktop"


def entry_text(channel):
    return ENTRY.format(name=MENU_NAMES[channel], base=base_name(channel),
                        placeholder=LAUNCHER_PLACEHOLDER)


def icons(channel):
    """[(source under the repository, path under an icon theme
    directory)], the PNG sizes first, then the SVG."""
    base = base_name(channel)
    found = [("%s/product_logo_%d.png" % (ICON_SOURCE_DIR, size),
              "hicolor/%dx%d/apps/%s.png" % (size, size, base))
             for size in ICON_SIZES]
    found.append(("%s/product_logo.svg" % ICON_SOURCE_DIR,
                  "hicolor/scalable/apps/%s.svg" % base))
    return found
