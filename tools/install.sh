#!/bin/bash
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
#
# Phi Browser's install script: installs, upgrades, downgrades and uninstalls
# the release tarball in the user's own directory, with no root:
#
#   curl -fsSL <address of this file> | bash
#   bash install.sh [--channel release|canary] [--version X.Y.Z] [--dry-run]
#                   [--no-desktop] [--no-apparmor]
#   bash install.sh --uninstall [--purge] [--channel release|canary]
#   bash install.sh --apparmor-only [--channel release|canary] [--dry-run]
#
# Layout (one root per channel):
#   ~/.local/share/phi-browser[-canary]/
#     versions/<version>/   the tarball's <version>/ directory, unchanged,
#                           plus .package-sha256: the published checksum of
#                           the tarball it came from. An installed version
#                           whose published package changed is fetched
#                           again (refused while Phi Browser runs from it)
#     current -> versions/<version>
#     phi-browser           a COPY of the current version's launcher
#     install.sh            for "phi-browser update / uninstall": the
#                           current version's install.sh, or this script
#                           when its package has none or one that does
#                           not parse
#     install-state         version, channel, arch, previous (key=value)
#     .lock                 flock(1) of the run in progress
#   ~/.local/bin/phi-browser[-canary] -> <root>/phi-browser
#   ~/.local/share/applications/phi-browser[-canary].desktop
#                         the applications menu entry, from the package's
#                         desktop/ directory; Exec is the launcher's path
#   ~/.local/share/icons/hicolor/<size>/apps/phi-browser[-canary].{png,svg}
#                         its icons (not with --no-desktop)
#   /etc/apparmor.d/phi-browser[-canary]
#                         only on a system that restricts user namespaces
#                         by AppArmor (Ubuntu 24.04 and later), and only
#                         when the user agrees: the AppArmor step, the one
#                         place that runs sudo
#
# The whole script is one { ... } block: bash reads it to the closing brace
# before it runs any of it, so a cut download runs nothing. Every state is
# in functions, so the installed copy can be written from `declare -f` also
# when this text came through a pipe. Nothing else it does needs root; it
# never changes anything outside the places above (and, with --uninstall
# --purge, the channel's own user data and cache).
{

phi_init() {
  PHI_BASE=${PHI_BROWSER_INSTALL_BASE:-https://github.com/phibrowser/phibrowser-linux}
  PHI_BASE=${PHI_BASE%/}
  PHI_VERSION_RE='^[0-9]+\.[0-9]+\.[0-9]+$'
  opt_channel=release
  opt_version=
  opt_uninstall=0
  opt_purge=0
  opt_dry=0
  opt_desktop=1
  # ask: ask on the terminal; no: --no-apparmor; only: --apparmor-only.
  opt_apparmor=ask
  staging=
  fail_as=
  fail_keeps=
  fail_switched=
  apparmor_failed=0
}

phi_say() {
  printf '%s\n' "$*"
}

# During an install (not a dry run) the reason is the last line of the
# output, as "Installation failed: ..." or "Update failed: ..."; before the
# switch to the new version an update also names the version still in use,
# after it the line names the new version and says to run it again.
phi_die() {
  local reason=$1 what
  if [ -z "${fail_as-}" ]; then
    printf 'install.sh: %s\n' "$reason" >&2
    exit "${2:-1}"
  fi
  if [ -n "${fail_switched-}" ]; then
    what=${fail_as%% *}
    reason="${reason%.}; Phi Browser $fail_switched is in place; run the ${what,,} again to finish it."
  elif [ -n "${fail_keeps-}" ] && phi_version_complete "$root/versions/$fail_keeps" "$fail_keeps"; then
    reason="${reason%.}; Phi Browser $fail_keeps is still installed and can be used."
  fi
  printf '%s: %s\n' "$fail_as" "$reason" >&2
  exit "${2:-1}"
}

phi_usage() {
  phi_say "Usage: install.sh [options]"
  phi_say "Installs Phi Browser into ~/.local/share/phi-browser (no root needed)."
  phi_say ""
  phi_say "  --channel release|canary  the channel (default release; canary is"
  phi_say "                            not published yet)"
  phi_say "  --version X.Y.Z           this version instead of the newest; an"
  phi_say "                            older one than installed is a downgrade;"
  phi_say "                            an installed one is fetched again when"
  phi_say "                            its published package changed"
  phi_say "  --uninstall               removes the program; keeps your data"
  phi_say "  --purge                   with --uninstall: removes your data too"
  phi_say "  --dry-run                 says what it would do; changes nothing"
  phi_say "  --no-desktop              does not add it to the applications menu"
  phi_say "  --no-apparmor             does not ask about the AppArmor step"
  phi_say "  --apparmor-only           only the AppArmor step (sudo): the profile"
  phi_say "                            that lets Phi Browser have its sandbox on"
  phi_say "                            Ubuntu 24.04 and later; installs nothing"
  phi_say "  --help                    this text"
  phi_say ""
  phi_say "PHI_BROWSER_INSTALL_BASE replaces the download address"
  phi_say "($PHI_BASE)."
}

phi_parse() {
  while [ $# -gt 0 ]; do
    case $1 in
      --channel)
        [ $# -ge 2 ] || phi_die "--channel needs a value: release or canary"
        case $2 in
          release | canary) opt_channel=$2 ;;
          *) phi_die "unknown channel '$2': release or canary" ;;
        esac
        shift
        ;;
      --version)
        [ $# -ge 2 ] || phi_die "--version needs a value such as 0.1.0"
        [[ $2 =~ $PHI_VERSION_RE ]] ||
          phi_die "'$2' is not a version such as 0.1.0"
        opt_version=$2
        shift
        ;;
      --uninstall) opt_uninstall=1 ;;
      --purge) opt_purge=1 ;;
      --dry-run) opt_dry=1 ;;
      --no-desktop) opt_desktop=0 ;;
      --no-apparmor)
        [ "$opt_apparmor" != only ] ||
          phi_die "--no-apparmor and --apparmor-only do not go together"
        opt_apparmor=no
        ;;
      --apparmor-only)
        [ "$opt_apparmor" != no ] ||
          phi_die "--no-apparmor and --apparmor-only do not go together"
        opt_apparmor=only
        ;;
      --help | -h)
        phi_usage
        exit 0
        ;;
      *) phi_die "unknown option '$1' (--help lists the options)" ;;
    esac
    shift
  done
  if [ "$opt_purge" = 1 ] && [ "$opt_uninstall" = 0 ]; then
    phi_die "--purge goes with --uninstall only"
  fi
  if [ "$opt_desktop" = 0 ] && [ "$opt_uninstall" = 1 ]; then
    phi_die "--no-desktop goes with an install only; --uninstall removes the menu entry too"
  fi
  if [ "$opt_apparmor" != ask ] && [ "$opt_uninstall" = 1 ]; then
    phi_die "--no-apparmor and --apparmor-only go with an install only"
  fi
  if [ "$opt_apparmor" = only ] && { [ -n "$opt_version" ] || [ "$opt_desktop" = 0 ]; }; then
    phi_die "--apparmor-only installs nothing: --version and --no-desktop do not go with it"
  fi
}

# The paths of the channel (one root per channel).
phi_paths() {
  [ -n "${HOME-}" ] && [ "${HOME#/}" != "$HOME" ] ||
    phi_die "HOME is not set to an absolute path"
  if [ "$opt_channel" = canary ]; then
    name=phi-browser-canary
  else
    name=phi-browser
  fi
  root=$HOME/.local/share/$name
  bindir=$HOME/.local/bin
  link=$bindir/$name
  launcher=$root/phi-browser
  # The channel's user data and cache (Chromium's rules,
  # chrome/common/chrome_paths_linux.cc), for --purge.
  data_dir=${CHROME_CONFIG_HOME:-${XDG_CONFIG_HOME:-$HOME/.config}}/$name
  cache_dir=${XDG_CACHE_HOME:-$HOME/.cache}/$name
  # The applications menu entry and its icons, named after the launcher's
  # CHROME_DESKTOP (<name>.desktop), under the icon theme's paths.
  apps=$HOME/.local/share/applications
  entry=$apps/$name.desktop
  icons=$HOME/.local/share/icons/hicolor
  # The sizes of the package's icons (ICON_SIZES of its generator).
  icon_files=()
  local size
  for size in 16 24 32 48 64 96 128 256; do
    icon_files+=("${size}x$size/apps/$name.png")
  done
  icon_files+=("scalable/apps/$name.svg")
  # The channel's AppArmor profile, the file the launcher looks for.
  # PHI_BROWSER_TEST_SYSROOT is set by the tests only, as in the launcher.
  sysroot=${PHI_BROWSER_TEST_SYSROOT-}
  profile_name=/etc/apparmor.d/$name
  profile=$sysroot$profile_name
}

phi_check_user() {
  [ "$(id -u)" != 0 ] ||
    phi_die "run it as your own user, not as root: it installs into your home directory, and Chromium does not start as root with a sandbox"
}

phi_check_machine() {
  local m
  m=$(uname -m)
  case $m in
    x86_64) arch=x86_64 ;;
    aarch64 | arm64) arch=aarch64 ;;
    *) phi_die "Phi Browser is built for x86_64 and aarch64 only; this machine is '$m'" ;;
  esac
}

# glibc 2.38 or newer.
phi_check_glibc() {
  local line major minor
  local need="Phi Browser needs glibc 2.38 or newer (for example Ubuntu 24.04, Debian 13, Fedora 39 or later)"
  line=$(getconf GNU_LIBC_VERSION 2>/dev/null)
  if [[ ! $line =~ ^glibc\ ([0-9]+)\.([0-9]+) ]]; then
    phi_die "$need; this system has no glibc (the GNU C library)"
  fi
  major=${BASH_REMATCH[1]}
  minor=${BASH_REMATCH[2]}
  if [ "$major" -lt 2 ] || { [ "$major" = 2 ] && [ "$minor" -lt 38 ]; }; then
    phi_die "$need; this system has ${line#glibc }"
  fi
}

phi_need() {
  command -v "$1" >/dev/null 2>&1 ||
    phi_die "install.sh needs $1; install it with your distribution's package manager"
}

phi_check_tools() {
  local tool
  if command -v curl >/dev/null 2>&1; then
    fetcher=curl
  elif command -v wget >/dev/null 2>&1; then
    fetcher=wget
  else
    phi_die "install.sh needs curl or wget; install one with your distribution's package manager"
  fi
  for tool in sha256sum tar gzip flock; do
    phi_need "$tool"
  done
}

# phi_fetch URL [FILE [progress]]: FILE, or standard output without one.
# With "progress", the fetcher shows its own progress on standard error
# when that is a terminal (wget only when it knows --show-progress).
phi_fetch() {
  local out=${2:--} show=0
  [ "${3-}" = progress ] && [ -t 2 ] && show=1
  if [ "$fetcher" = curl ]; then
    if [ "$show" = 1 ]; then
      curl -fSL --progress-bar -o "$out" -- "$1"
    else
      curl -fsSL -o "$out" -- "$1"
    fi
  elif [ "$show" = 1 ] && [[ $(wget --help 2>&1) == *--show-progress* ]]; then
    wget -q --show-progress -O "$out" -- "$1"
  else
    wget -q -O "$out" -- "$1"
  fi
}

phi_latest() {
  local url=$PHI_BASE/releases/latest/download/VERSION line
  line=$(phi_fetch "$url") || phi_die "cannot read the newest version from $url"
  line=${line%%[[:space:]]*}
  [[ $line =~ $PHI_VERSION_RE ]] ||
    phi_die "$url does not hold a version such as 0.1.0"
  printf '%s' "$line"
}

# phi_older A B: A is an older version than B.
phi_older() {
  local a1 a2 a3 b1 b2 b3
  IFS=. read -r a1 a2 a3 <<<"$1"
  IFS=. read -r b1 b2 b3 <<<"$2"
  [ "$a1" -ne "$b1" ] && { [ "$a1" -lt "$b1" ]; return; }
  [ "$a2" -ne "$b2" ] && { [ "$a2" -lt "$b2" ]; return; }
  [ "$a3" -lt "$b3" ]
}

# Two runs at once would write the same directories: the second says which
# run holds the lock and stops (no wait: how long to wait is not ours to
# choose).
phi_lock() {
  local pid cmd part
  exec 9>>"$root/.lock" || phi_die "cannot open $root/.lock"
  if ! flock -n 9; then
    read -r pid 2>/dev/null <"$root/.lock"
    cmd=
    if [ -n "$pid" ] && [ -r "/proc/$pid/cmdline" ]; then
      while IFS= read -r -d '' part; do cmd+="$part "; done <"/proc/$pid/cmdline"
    fi
    phi_die "another install.sh run (pid ${pid:-unknown}${cmd:+: ${cmd% }}) is working in $root; two runs at once would write the same files. Run it again when that one has ended."
  fi
  : >"$root/.lock"
  printf '%s\n' "$$" >&9
}

# Left by a run that was killed: only a run holding the lock gets here.
phi_clean_stale() {
  local f
  for f in "$root"/.staging-* "$root"/.tmp-*; do
    [ -e "$f" ] || [ -L "$f" ] || continue
    rm -rf -- "$f"
  done
}

phi_on_exit() {
  [ -n "$staging" ] && rm -rf -- "$staging"
}

# A version directory as the tarball holds it: chrome, the launcher and a
# VERSION file naming that version.
phi_version_complete() {
  local dir=$1 version=$2 line
  [ -d "$dir" ] && [ ! -L "$dir" ] && [ -f "$dir/chrome" ] &&
    [ -x "$dir/chrome" ] && [ -f "$dir/phi-browser" ] && [ -f "$dir/VERSION" ] ||
    return 1
  read -r line <"$dir/VERSION" && [ "$line" = "$version" ]
}

# The published tarball of VERSION for this machine (file) and its address
# (url).
phi_tarball() {
  file=phi-browser-$1-$arch.tar.gz
  url=$PHI_BASE/releases/download/v$1/$file
}

# phi_checksum_in FILE NAME: prints the checksum that FILE, a .sha256 file
# (one line, sha256sum's format), gives for the file NAME.
phi_checksum_in() {
  local sha='' line
  while IFS= read -r line || [ -n "$line" ]; do
    [ -z "$sha" ] || phi_die "$2.sha256 has more than one line"
    sha=$line
  done <"$1"
  [[ $sha =~ ^([0-9a-f]{64})\ [\ *](.*)$ ]] && [ "${BASH_REMATCH[2]}" = "$2" ] ||
    phi_die "$2.sha256 is not a checksum line for $2"
  printf '%s' "${BASH_REMATCH[1]}"
}

# phi_package_changed VERSION: the installed VERSION did not come from the
# tarball published now. Its record (.package-sha256) is compared with the
# published .sha256, the one file fetched; a copy without a record (an
# older install.sh made it) counts as changed without that check.
phi_package_changed() {
  local record=$root/versions/$1/.package-sha256 had='' text published file url
  [ -f "$record" ] && read -r had <"$record"
  [[ $had =~ ^[0-9a-f]{64}$ ]] || return 0
  phi_tarball "$1"
  # Into memory, not a file: a failed fetch leaves nothing behind.
  text=$(phi_fetch "$url.sha256") || phi_die "cannot download $url.sha256"
  published=$(phi_checksum_in /dev/stdin "$file" <<<"$text") || exit 1
  [ "$published" != "$had" ]
}

# phi_refuse_running VERSION: stops (exit code 2, as the uninstall) while
# Phi Browser runs from VERSION's directory. A replacement keeps the
# directory's name, and a running browser keeps opening files by that path
# (base/path_service.cc caches DIR_EXE), so it would mix the files of the
# two packages; an update has no such problem: its version has a directory
# of its own.
phi_refuse_running() {
  local pids
  pids=$(phi_users_of "$root/versions/$1")
  [ -z "$pids" ] ||
    phi_die "Phi Browser $1 is running from $root/versions/$1 (pid $pids), and its files cannot be replaced while it runs; quit Phi Browser, then run the command again." 2
}

# Downloads, verifies and unpacks VERSION into $staging/<version>, and
# writes there the record of the tarball's checksum (.package-sha256).
phi_download() {
  local version=$1 file url want got entry
  phi_tarball "$version"
  phi_say "Downloading $url"
  phi_fetch "$url" "$staging/$file" progress || phi_die "cannot download $url"
  phi_fetch "$url.sha256" "$staging/$file.sha256" ||
    phi_die "cannot download $url.sha256"
  want=$(phi_checksum_in "$staging/$file.sha256" "$file") || exit 1
  got=$(sha256sum <"$staging/$file") || phi_die "sha256sum failed"
  got=${got%% *}
  [ "$got" = "$want" ] ||
    phi_die "$file does not match its checksum (the download is damaged or incomplete); nothing was changed"
  rm -f -- "$staging/$file.sha256"
  # One top-level directory named after the version; nothing outside it.
  tar -tzf "$staging/$file" >"$staging/list" ||
    phi_die "$file is not a readable tar.gz archive"
  while IFS= read -r entry; do
    case /$entry/ in
      */../*) phi_die "$file holds an entry outside its directory: $entry" ;;
    esac
    case $entry in
      "$version" | "$version"/*) ;;
      *) phi_die "$file holds '$entry'; only a directory $version/ was expected" ;;
    esac
  done <"$staging/list"
  # Files and directories only: a package holds no links, and a link
  # could point the unpacking outside the staging directory.
  tar -tvzf "$staging/$file" >"$staging/list" ||
    phi_die "$file is not a readable tar.gz archive"
  while IFS= read -r entry; do
    case $entry in
      -* | d*) ;;
      *) phi_die "$file holds an entry that is not a file or a directory: $entry" ;;
    esac
  done <"$staging/list"
  mkdir -- "$staging/unpack" || phi_die "cannot write to $staging"
  if ! tar -xzf "$staging/$file" -C "$staging/unpack"; then
    phi_die "unpacking $file failed (is the disk full?); nothing was changed"
  fi
  rm -f -- "$staging/$file" "$staging/list"
  phi_version_complete "$staging/unpack/$version" "$version" ||
    phi_die "$file is not a Phi Browser $version package (chrome, phi-browser and VERSION $version expected)"
  printf '%s\n' "$want" >"$staging/unpack/$version/.package-sha256" ||
    phi_die "cannot write to $staging"
}

# Names of the system libraries chrome or the client library cannot find.
phi_missing_libs() {
  local dir=$1 f line out missing=()
  local not_found='^[[:space:]]*([^[:space:]]+)[[:space:]]+=>[[:space:]]+not found'
  local bad_version=': ([^: ]+): version .([^ ]+). not found'
  command -v ldd >/dev/null 2>&1 || return 0
  for f in "$dir/chrome" "$dir/libphi_client.so"; do
    [ -e "$f" ] || continue
    out=$(ldd "$f" 2>&1)
    while IFS= read -r line; do
      if [[ $line =~ $not_found ]]; then
        missing+=("${BASH_REMATCH[1]}")
      elif [[ $line =~ $bad_version ]]; then
        missing+=("${BASH_REMATCH[1]##*/} (${BASH_REMATCH[2]})")
      fi
    done <<<"$out"
  done
  [ "${#missing[@]}" -gt 0 ] || return 0
  local seen=" " m
  phi_say ""
  phi_say "Missing system libraries: Phi Browser will not start until they are installed"
  phi_say "(with your distribution's package manager):"
  for m in "${missing[@]}"; do
    case $seen in *" $m "*) continue ;; esac
    seen+="$m "
    phi_say "  $m"
  done
}

# The text of this script, from its functions: the same whether it was read
# from a file or from a pipe.
phi_self_text() {
  local fn
  printf '#!/bin/bash\n'
  printf '# Copyright 2026 Phinomenon Inc.\n'
  printf '# Licensed under the Apache License, Version 2.0; see the LICENSE file.\n'
  printf '# Phi Browser install.sh, installed copy (written from declare -f by the\n'
  printf '# install script); "phi-browser update" and "phi-browser uninstall" run it.\n'
  printf '{\n\n'
  declare -f main
  while read -r _ _ fn; do
    case $fn in phi_*) declare -f "$fn" ;; esac
  done < <(declare -F)
  printf '\nmain "$@"; }\n'
}

# phi_script_copy PACKAGED: writes $root/.tmp-install.sh, the installed copy
# of the script: the package's install.sh (PACKAGED) when it is a regular
# file that bash -n accepts, so the script and the package are of one version
# (it came in the package, checked with its checksum when downloaded);
# otherwise (a package without one, as 0.1.1's, or one that does not parse)
# this script's own text, and nothing is said about it.
phi_script_copy() {
  if [ -f "$1" ] && [ ! -L "$1" ] && bash -n -- "$1" 2>/dev/null &&
    cp -- "$1" "$root/.tmp-install.sh"; then
    return 0
  fi
  # shellcheck disable=SC2015 # "|| die" is meant to catch a failure of either step
  phi_self_text >"$root/.tmp-install.sh" && bash -n "$root/.tmp-install.sh" ||
    phi_die "cannot write $root/install.sh"
}

# phi_put NAME MODE: moves $root/.tmp-NAME into place in one rename.
phi_put() {
  # shellcheck disable=SC2015 # "|| die" is meant to catch a failure of either step
  chmod "$2" -- "$root/.tmp-$1" && mv -f -- "$root/.tmp-$1" "$root/$1" ||
    phi_die "cannot write $root/$1"
}

phi_read_state() {
  local key value
  state_previous=
  [ -f "$root/install-state" ] || return 0
  while IFS='=' read -r key value; do
    [ "$key" = previous ] && state_previous=$value
  done <"$root/install-state"
}

# phi_first_line FILE: its first line, also without a line end. Not the
# shell's read: a /proc/sys file answers a read past its start with
# end-of-file (as the launcher's first_line).
phi_first_line() {
  [ -r "$1" ] && head -n 1 -- "$1" 2>/dev/null
}

# The restriction of Ubuntu 24.04 and later: the AppArmor module in force
# and kernel.apparmor_restrict_unprivileged_userns = 1. The same files and
# values as the launcher's AppArmor rule; a test keeps the two equal.
phi_userns_restricted() {
  [ "$(phi_first_line "$sysroot/sys/module/apparmor/parameters/enabled")" = Y ] &&
    [ "$(phi_first_line "$sysroot/proc/sys/kernel/apparmor_restrict_unprivileged_userns")" = 1 ]
}

# The profile, written like Ubuntu's /etc/apparmor.d/chrome, for the
# channel's root under every home: a new version directory matches it too,
# so an update needs no new one.
phi_profile_text() {
  printf '%s\n' \
    "# Phi Browser: written by install.sh's AppArmor step. Like" \
    "# /etc/apparmor.d/chrome, it allows everything; it gives the browser a name" \
    "# and the user namespaces its sandbox needs on a system that restricts them." \
    "" \
    "abi <abi/4.0>," \
    "include <tunables/global>" \
    "" \
    "profile $name @{HOME}/.local/share/$name/versions/*/chrome flags=(unconfined) {" \
    "  userns," \
    "" \
    "  # Site-specific additions and overrides. See local/README for details." \
    "  include if exists <local/$name>" \
    "}"
}

phi_apparmor_why() {
  phi_say "This system lets a program use user namespaces only when an AppArmor profile"
  phi_say "allows it (kernel.apparmor_restrict_unprivileged_userns = 1): without one, Phi"
  phi_say "Browser has no sandbox and does not start. The AppArmor step writes"
  phi_say "$profile_name for ~/.local/share/$name/versions/*/chrome"
  phi_say "and loads it, with sudo, once (updates need no new one). Any program running"
  phi_say "as you could place a \"chrome\" there and get the same permission."
}

# Writes and loads the profile with sudo; says what went wrong and fails
# when either step fails.
phi_apparmor_write() {
  local tmp
  # shellcheck disable=SC2015 # "||" is meant to catch a failure of either step
  tmp=$(mktemp) && phi_profile_text >"$tmp" || {
    [ -n "$tmp" ] && rm -f -- "$tmp"
    phi_say "Could not write a temporary file for the AppArmor profile; nothing was changed."
    return 1
  }
  if ! sudo install -m 644 -- "$tmp" "$profile"; then
    rm -f -- "$tmp"
    phi_say "sudo did not write $profile_name; nothing was changed."
    return 1
  fi
  rm -f -- "$tmp"
  if ! sudo apparmor_parser -r "$profile"; then
    phi_say "$profile_name is written but could not be loaded (apparmor_parser -r failed)."
    return 1
  fi
  phi_say "Wrote and loaded $profile_name: Phi Browser can have its sandbox."
}

# --apparmor-only: the step alone; asked for, so no question.
phi_apparmor_only() {
  phi_check_user
  if ! phi_userns_restricted; then
    phi_say "This system does not restrict user namespaces by AppArmor: the profile is not needed. Nothing was changed."
    return 0
  fi
  if [ "$opt_dry" = 1 ]; then
    phi_say "Would write $profile_name and load it with: sudo apparmor_parser -r $profile_name"
    phi_say "Nothing was changed."
    return 0
  fi
  phi_apparmor_why
  phi_apparmor_write ||
    phi_die "the AppArmor step failed; run it again with: install.sh --channel $opt_channel --apparmor-only"
}

# The system restricts user namespaces and the channel's profile is not
# there, or this run's AppArmor step failed.
phi_apparmor_missing() {
  [ "$apparmor_failed" = 1 ] || { phi_userns_restricted && [ ! -e "$profile" ]; }
}

# After an install, on a restricted system without the channel's profile:
# explains, asks once on the terminal (never on standard input, which is
# the script itself under curl | bash) and runs sudo only on a yes. Never
# fails the install; when the profile is still missing, the result line
# names the command that does the step later.
phi_apparmor_offer() {
  local tty=$sysroot/dev/tty answer=''
  phi_apparmor_missing || return 0
  phi_say ""
  if [ "$opt_dry" = 1 ]; then
    phi_say "Would ask about the AppArmor step: write $profile_name and load it with sudo."
    return 0
  fi
  if [ "$opt_apparmor" = no ]; then
    phi_say "Skipped the AppArmor step (--no-apparmor)."
    return 0
  fi
  if ! { : <"$tty"; } 2>/dev/null; then
    phi_say "Skipped the AppArmor step: no terminal to ask on; run the command below in"
    phi_say "a terminal."
    return 0
  fi
  phi_apparmor_why
  printf 'Write and load the profile now with sudo? [y/N] ' >>"$tty"
  read -r answer <"$tty"
  case $answer in
    [yY] | [yY][eE][sS]) ;;
    *)
      phi_say "Skipped the AppArmor step."
      return 0
      ;;
  esac
  phi_apparmor_write || apparmor_failed=1
  return 0
}

# The last lines of an install: what happened, then how to start it, or,
# while the AppArmor profile is missing, the command that does that step.
# phi_result VERSION OLD DOWNGRADE FETCHED [REPLACE OLD_BUILD]: REPLACE as
# phi_install's replace, OLD_BUILD the build number of the copy replaced.
phi_result() {
  local version=$1 old=$2 downgrade=$3 fetched=$4 replace=${5:-0}
  local old_build=${6-} new_build what ending=" successfully."
  new_build=$(phi_first_line "$root/versions/$version/BUILD")
  if [ -n "$old" ] && [ "$old" != "$version" ]; then
    if [ "$downgrade" = 1 ]; then
      what="Phi Browser was changed from $old back to $version"
    else
      what="Phi Browser was updated from $old to $version"
    fi
  elif [ "$fetched" = 0 ]; then
    what="Phi Browser $version was already installed"
    ending="; nothing to update."
  elif [ "$replace" != 0 ] && [ -n "$old_build" ] && [ -n "$new_build" ] &&
    [ "$old_build" != "$new_build" ]; then
    what="Phi Browser $version (build $old_build) was replaced by build $new_build"
  elif [ "$replace" = 1 ]; then
    what="Phi Browser $version was replaced by another package of it"
  elif [ "$old" = "$version" ]; then
    what="Phi Browser $version was reinstalled"
  else
    what="Phi Browser $version was installed"
  fi
  phi_say ""
  # A test build (its package carries VM_TEST) says so, above the two
  # closing lines. The installed version decides, not what was served.
  if [ -f "$root/versions/$version/VM_TEST" ]; then
    phi_say "This is a VM test build, not a release."
  fi
  if phi_apparmor_missing; then
    phi_say "$what, but it cannot start until the AppArmor step is done:"
    phi_say "  $root/install.sh --channel $opt_channel --apparmor-only"
    return 0
  fi
  phi_say "$what$ending"
  case ":${PATH-}:" in
    *":$bindir:"*) phi_say "Start it with: ${link##*/}" ;;
    *)
      phi_say "$bindir is not in your PATH; add it, e.g. in ~/.profile:"
      # shellcheck disable=SC2016 # printed as typed, for the user to copy
      phi_say '  export PATH="$HOME/.local/bin:$PATH"'
      phi_say "or start it with: $link"
      ;;
  esac
}

phi_install() {
  local version old='' downgrade=0 fetched=0
  if [ "$opt_dry" = 0 ]; then
    fail_as="Installation failed"
    if [ -L "$root/current" ]; then
      fail_as="Update failed"
      fail_keeps=$(readlink -- "$root/current")
      fail_keeps=${fail_keeps#versions/}
    fi
  fi
  phi_check_user
  phi_check_machine
  phi_check_glibc
  phi_check_tools
  version=${opt_version:-$(phi_latest)} || exit 1
  if [ -L "$root/current" ]; then
    old=$(readlink -- "$root/current")
    old=${old#versions/}
  fi
  if [ "$opt_dry" = 1 ]; then
    phi_say "Would install Phi Browser $version ($arch, channel $opt_channel) into $root${old:+ (installed: $old)},"
    phi_say "and link $link to its launcher."
    if [ "$opt_desktop" = 1 ]; then
      phi_say "Would add it to the applications menu: $entry, with its icons in $icons."
    else
      phi_say "Would leave the applications menu alone (--no-desktop)."
    fi
    phi_apparmor_offer
    phi_say "Nothing was changed."
    return 0
  fi
  mkdir -p -- "$root" || phi_die "cannot create $root"
  phi_lock
  phi_clean_stale
  if [ -n "$old" ] && [[ $old =~ $PHI_VERSION_RE ]] && phi_older "$version" "$old"; then
    if [ -z "$opt_version" ]; then
      phi_say "Phi Browser $old is installed, newer than the newest published $version; nothing was changed."
      phi_say "To go back to $version anyway: install.sh --version $version"
      return 0
    fi
    downgrade=1
  fi
  phi_read_state

  # replace: 1, the installed copy came from another tarball than the one
  # published now; 2, it has no record of its tarball.
  local replace=0 old_build=''
  if phi_version_complete "$root/versions/$version" "$version" &&
    phi_package_changed "$version"; then
    replace=2
    [ -f "$root/versions/$version/.package-sha256" ] && replace=1
    old_build=$(phi_first_line "$root/versions/$version/BUILD")
    phi_refuse_running "$version"
  fi
  if [ "$replace" != 0 ] || ! phi_version_complete "$root/versions/$version" "$version"; then
    staging=$(mktemp -d -- "$root/.staging-XXXXXXXX") ||
      phi_die "cannot write to $root"
    if [ "$replace" = 0 ] && [ -e "$root/versions/$version" ]; then
      mv -- "$root/versions/$version" "$staging/broken" ||
        phi_die "cannot move the damaged $root/versions/$version away"
    fi
    phi_download "$version"
    mkdir -p -- "$root/versions" || phi_die "cannot create $root/versions"
    if [ "$replace" != 0 ]; then
      # Once more: it may have been started during the download.
      phi_refuse_running "$version"
      mv -T -- "$root/versions/$version" "$staging/replaced" ||
        phi_die "cannot move the installed $root/versions/$version away"
      if ! mv -T -- "$staging/unpack/$version" "$root/versions/$version"; then
        if ! mv -T -- "$staging/replaced" "$root/versions/$version"; then
          # Not removed on exit: the installed copy is in there.
          local kept=$staging/replaced
          staging=
          phi_die "cannot move $version into $root/versions, nor the installed copy back; it is in $kept"
        fi
        phi_die "cannot move $version into $root/versions"
      fi
    else
      mv -T -- "$staging/unpack/$version" "$root/versions/$version" ||
        phi_die "cannot move $version into $root/versions"
    fi
    rm -rf -- "$staging"
    staging=
    fetched=1
  else
    phi_say "Phi Browser $version is already in $root; repairing the rest."
  fi

  cp -- "$root/versions/$version/phi-browser" "$root/.tmp-phi-browser" ||
    phi_die "cannot write $root"
  phi_put phi-browser 755
  phi_script_copy "$root/versions/$version/install.sh"
  phi_put install.sh 755
  # shellcheck disable=SC2015 # "|| die" is meant to catch a failure of either step
  ln -sfn -- "versions/$version" "$root/.tmp-current" &&
    mv -fT -- "$root/.tmp-current" "$root/current" ||
    phi_die "cannot switch $root/current to $version"
  fail_switched=$version
  local previous=$state_previous
  [ -n "$old" ] && [ "$old" != "$version" ] && previous=$old
  printf 'version=%s\nchannel=%s\narch=%s\nprevious=%s\n' \
    "$version" "$opt_channel" "$arch" "$previous" >"$root/.tmp-install-state" ||
    phi_die "cannot write $root/install-state"
  phi_put install-state 644
  phi_link
  phi_desktop "$version"
  phi_prune "$version" "$previous"
  [ "$fetched" = 0 ] || phi_say "Phi Browser $version is in $root."
  if [ -n "$old" ] && [ "$old" != "$version" ]; then
    phi_say "It replaces $old from the next start; a browser that is open keeps running $old."
  fi
  if [ "$downgrade" = 1 ]; then
    phi_say "This is a downgrade from $old: $old may have changed your data in $data_dir in a way $version cannot read."
  fi
  phi_missing_libs "$root/versions/$version"
  phi_apparmor_offer
  phi_result "$version" "$old" "$downgrade" "$fetched" "$replace" "$old_build"
}

# The pids of this user's processes whose executable is in DIR: chrome and
# all its children run /proc/self/exe, chrome_crashpad_handler is beside it,
# and a running browser keeps opening files of its own version directory
# (FILE_EXE is the resolved /proc/self/exe, base/base_paths_posix.cc:40-45;
# DIR_EXE its directory, base/base_paths.cc:61-75).
phi_users_of() {
  local dir p exe pids=
  dir=$(readlink -f -- "$1") || return 0
  for p in /proc/[0-9]*; do
    exe=$(readlink -- "$p/exe" 2>/dev/null) || continue
    case $exe in "$dir"/*) pids+="${pids:+ }${p#/proc/}" ;; esac
  done
  printf '%s' "$pids"
}

# Keeps the current and the previous version; removes the others unless a
# process still uses them.
phi_prune() {
  local current=$1 previous=$2 dir v pids
  for dir in "$root"/versions/*; do
    [ -d "$dir" ] || continue
    v=${dir##*/}
    if [ "$v" = "$current" ] || [ "$v" = "$previous" ]; then
      continue
    fi
    pids=$(phi_users_of "$dir")
    if [ -n "$pids" ]; then
      phi_say "Kept $v: still in use (pid $pids); the next run removes it."
      continue
    fi
    rm -rf -- "$dir" || phi_say "Could not remove $dir."
  done
}

phi_link_is_ours() {
  [ -L "$link" ] && [ "$(readlink -- "$link")" = "$launcher" ]
}

# ~/.local/bin/<name> -> the launcher, unless something else is there.
phi_link() {
  phi_link_is_ours && return 0
  if [ -e "$link" ] || [ -L "$link" ]; then
    phi_say "$link is not a link to $launcher; left alone."
    return 0
  fi
  # shellcheck disable=SC2015 # "|| die" is meant to catch a failure of either step
  mkdir -p -- "$bindir" && ln -sfn -- "$launcher" "$bindir/.tmp-$name" &&
    mv -fT -- "$bindir/.tmp-$name" "$link" ||
    phi_die "cannot link $link"
}

# phi_exec_arg PATH: PATH as the program of a desktop entry's Exec, by the
# Desktop Entry Specification 1.5, "The Exec key": as it is when it holds
# none of the reserved characters the specification lists, otherwise in
# double quotes, with '"', '`', '$' and '\' escaped by a backslash and the
# string rules then doubling every backslash; '%' is doubled in both forms.
# Plain where it can be, as Chromium's packages write it
# (chrome/installer/linux/common/desktop.template:108): xdg-settings takes
# the first word of Exec as the program and does not unquote it. Fails on a
# control character, which no entry can hold.
phi_exec_arg() {
  local path=$1 out='' c i
  [[ $path != *[[:cntrl:]]* ]] || return 1
  # The reserved characters but tab and newline (control characters).
  if [[ $path != *[\ \"\'\\\>\<\~\|\&\;\$\*\?\#\(\)\`]* ]]; then
    printf '%s' "${path//'%'/%%}"
    return 0
  fi
  for ((i = 0; i < ${#path}; i++)); do
    c=${path:i:1}
    case $c in
      '"' | '`' | '$') out+="\\\\$c" ;;
      \\) out+="\\\\\\\\" ;;
      %) out+=%% ;;
      *) out+=$c ;;
    esac
  done
  printf '"%s"' "$out"
}

# phi_desktop_put SOURCE TARGET: copies SOURCE beside TARGET and renames it
# into place (mode 0644). Says nothing; fails if any step fails, leaving no
# temporary file.
phi_desktop_put() {
  local tmp=${2%/*}/.${2##*/}.tmp
  {
    mkdir -p -- "${2%/*}" && cp -- "$1" "$tmp" && chmod 644 -- "$tmp" &&
      mv -f -- "$tmp" "$2"
  } 2>/dev/null && return 0
  rm -f -- "$tmp" 2>/dev/null
  return 1
}

# The text of the package's entry FILE with the launcher's Exec argument
# ARG in place of the placeholder.
phi_desktop_text() {
  # The placeholder of the package's entry (LAUNCHER_PLACEHOLDER of the
  # package's generator).
  local line mark=@@PHI_LAUNCHER@@
  while IFS= read -r line || [ -n "$line" ]; do
    if [[ $line == *"$mark"* ]]; then
      printf '%s%s%s\n' "${line%%"$mark"*}" "$2" "${line#*"$mark"}"
    else
      printf '%s\n' "$line"
    fi
  done <"$1"
}

# The menus and the icon theme read caches; the tools that refresh them are
# optional, and a failing one changes nothing the user needs to know. The
# icon theme as xdg-utils' xdg-icon-resource does it: its directory is
# touched, and its cache refreshed only when it has one (none is made).
phi_desktop_refresh() {
  if [ -d "$apps" ] && command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q "$apps" >/dev/null 2>&1
  fi
  [ -d "$icons" ] || return 0
  touch -- "$icons" 2>/dev/null
  if [ -f "$icons/icon-theme.cache" ] &&
    command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -f -t "$icons" >/dev/null 2>&1
  fi
  return 0
}

phi_desktop_failed() {
  phi_say "Could not add Phi Browser to the applications menu ($1); the browser"
  phi_say "itself is installed and starts with: $launcher"
}

# Adds the version's entry and icons to the applications menu, replacing
# those of an earlier install: the icons first, then the entry, each file
# renamed into place. A package without them leaves the menu as it is (an
# earlier entry starts the launcher, whatever version it runs). An icon
# size the package does not have is skipped: this script also installs
# releases made before a size was added. A failure here stops at that
# file, says so and does not undo or fail the install; the icons written
# before it stay, and the next run writes them all again.
phi_desktop() {
  local pkg=$root/versions/$1/desktop arg rel tmp
  [ "$opt_desktop" = 1 ] && [ -f "$pkg/$name.desktop" ] || return 0
  if ! arg=$(phi_exec_arg "$launcher"); then
    phi_desktop_failed "its path holds a line break or another control character"
    return 0
  fi
  for rel in "${icon_files[@]}"; do
    [ -e "$pkg/hicolor/$rel" ] || continue
    phi_desktop_put "$pkg/hicolor/$rel" "$icons/$rel" || {
      phi_desktop_failed "cannot write $icons/$rel"
      return 0
    }
  done
  tmp=$apps/.$name.desktop.tmp
  if ! {
    mkdir -p -- "$apps" && phi_desktop_text "$pkg/$name.desktop" "$arg" >"$tmp" &&
      chmod 644 -- "$tmp" && mv -f -- "$tmp" "$entry"
  } 2>/dev/null; then
    rm -f -- "$tmp" 2>/dev/null
    phi_desktop_failed "cannot write $entry"
    return 0
  fi
  phi_desktop_refresh
  phi_say "Added Phi Browser to the applications menu ($entry)."
}

# Removes this channel's entry and icons (and a temporary file a killed run
# left); the other channel's are named differently. Being the default
# browser is the desktop's setting and has no "unset": left as it is.
phi_desktop_remove() {
  local f rel
  for f in "$entry" "$apps/.$name.desktop.tmp"; do
    [ -e "$f" ] || [ -L "$f" ] || continue
    rm -f -- "$f" || phi_say "Could not remove $f."
  done
  for rel in "${icon_files[@]}"; do
    for f in "$icons/$rel" "$icons/${rel%/*}/.${rel##*/}.tmp"; do
      [ -e "$f" ] || [ -L "$f" ] || continue
      rm -f -- "$f" || phi_say "Could not remove $f."
    done
  done
  phi_desktop_refresh
}

# Every entry of the root is one this script writes (a failed first install
# leaves only .lock, a killed run a .staging-* too).
phi_root_is_ours() {
  local f
  [ -d "$root" ] && [ ! -L "$root" ] || return 1
  for f in "$root"/* "$root"/.[!.]*; do
    [ -e "$f" ] || [ -L "$f" ] || continue
    case ${f##*/} in
      versions | current | phi-browser | install.sh | install-state | .lock | \
        .staging-* | .tmp-*) ;;
      *) return 1 ;;
    esac
  done
}

# Uninstall: not while the browser runs (exit code 2), only what this script put there, the user's data kept
# unless asked for.
phi_uninstall() {
  local pids
  phi_check_user
  phi_need flock
  if [ ! -e "$root" ] && [ ! -L "$root" ]; then
    phi_say "Phi Browser ($opt_channel) is not installed in $root."
  elif ! phi_root_is_ours; then
    phi_die "$root holds files this script does not write; left alone"
  elif [ "$opt_dry" = 1 ]; then
    phi_say "Would remove $root, and $link if it links to it."
    phi_say "Would remove the applications menu entry $entry and its icons in $icons."
  else
    phi_lock
    pids=$(phi_users_of "$root/versions")
    [ -z "$pids" ] ||
      phi_die "Phi Browser is running from $root (pid $pids); close it, then uninstall again. Nothing was removed." 2
  fi
  if [ "$opt_dry" = 1 ]; then
    [ "$opt_purge" = 1 ] && phi_say "Would remove your data: $data_dir and $cache_dir."
    phi_say "Nothing was changed."
    return 0
  fi
  if phi_link_is_ours; then
    rm -f -- "$link" || phi_die "cannot remove $link"
  fi
  if [ -e "$root" ]; then
    rm -rf -- "$root" || phi_die "cannot remove all of $root"
    phi_say "Removed Phi Browser from $root."
  fi
  phi_desktop_remove
  if [ "$opt_purge" = 1 ]; then
    rm -rf -- "$data_dir" "$cache_dir" || phi_die "cannot remove $data_dir or $cache_dir"
    phi_say "Removed your data: $data_dir and $cache_dir."
  else
    phi_say "Your data is kept in $data_dir; uninstall with --purge to remove it too."
  fi
  if [ -e "$profile" ]; then
    phi_say "The AppArmor profile $profile_name needs root to remove; uninstalling"
    phi_say "runs no sudo. To remove it yourself:"
    phi_say "  sudo apparmor_parser -R $profile_name"
    phi_say "  sudo rm $profile_name"
  fi
  return 0
}

main() {
  phi_init
  phi_parse "$@"
  if [ "$opt_channel" = canary ] && [ "$opt_uninstall" = 0 ]; then
    phi_die "the canary channel is not published yet; nothing was installed"
  fi
  phi_paths
  trap phi_on_exit EXIT
  if [ "$opt_uninstall" = 1 ]; then
    phi_uninstall
  elif [ "$opt_apparmor" = only ]; then
    phi_apparmor_only
  else
    phi_install
  fi
}

main "$@"; }
