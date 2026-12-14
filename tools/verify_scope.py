#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Prints the features of the verification map to re-run after a change.

  verify_scope.py [--client-range A..B] [--framework-range A..B] [--ids]
                  [REPO:PATH ...]

The features to re-run are the core set, the smoke set and every feature
whose "Depends on" section has a pattern matching a changed file. The map is
.claude/skills/verify-phi-linux/features/: README.md names, in sections,
  Core set                           ids always re-run
  Smoke set                          ids re-run with any change that could
                                     alter the binary's behaviour
  Run everything when these change   shared plumbing: every feature
  Changes nothing in the binary      tests, docs, check tools: no feature
  Narrow by function                 `FILE#fn,fn` ids: a changed file whose
                                     hunks all lie in functions a rule names
                                     selects those ids, not the file's
                                     whole list
each other *.md there is a feature, its id the file name, with a
"## Depends on" section. A feature also depends on its own drive file and
on the helper modules that file imports (read from the *.py files).

A helper module of the features that parses a client file says so: it
declares READS (the files of client/ it reads), USES and FIXED (which of its
functions and names stand for a command, chord or menu row, see
key_helpers.py) and changes(old, new) (the tokens of what differs between
two versions of those files). A feature depends on the client files of every
such module its files use, without a Depends-on line, and for a change of one
of them given as a range (both ends can be read) it is selected when its
files name a command, chord or row that differs; any other change of the
files, one the module cannot read at an end and a file given as a bare path
select every feature that uses the module. The reason printed beside a
feature says which tokens selected it. The hand-written Depends-on lines
still select as before.

A changed file that no rule names selects EVERY feature and the output says
so (fail safe): a missing rule must cost a longer run, never a missed one.

A pattern and a changed file are both REPO:PATH, where REPO is client (this
repository) or framework (the framework's Chromium checkout) and
PATH is relative to that repository's root. In a pattern * matches within
one path segment and ** any number of segments. Patterns are the backticked
REPO:PATH texts at the start of the bullets of those sections.

Changed files come from the command line, from git diff of a range, or
both. Prints one line per feature, id<TAB>reasons, the core set first; then
comment lines: the files that change nothing in the binary, and the files no
rule names. --ids prints the ids alone on one line,
for `verify.py run $(verify_scope.py --ids ...)`.

A new framework commit (the "commit" of .claude/framework-checkout.json, of
framework.lock before the two were split) moves the client to another
framework: with a --client-range the framework range is read at both ends of
it and used, and the commit change itself counts for nothing;
--framework-range overrides it. A lock change that cannot be turned into a
range (no commit at an end), or one given as a bare path, selects
everything: a rebase or an interface change is the case for the full run.

A map without a feature is "nothing to verify yet": a comment line says so
(on stderr with --ids, whose output is then an empty line), the changed
files are all listed as depended on by no feature, and the exit code is 0
as for any answer. It is not a statement that the change is verified.
"""

import argparse
import ast
import collections
import fnmatch
import importlib.util
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import framework_base  # noqa: E402

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FEATURES_DIR = os.path.join(REPO_DIR, ".claude", "skills", "verify-phi-linux",
                            "features")
REPOS = ("client", "framework")
FEATURES_REL = ".claude/skills/verify-phi-linux/features/"
LOCK_PATH = "client:framework.lock"
# The framework's checkout description (tools/framework_base.py): a new
# "commit" in it moves the client to another framework, as the lock's did.
CHECKOUT_PATH = "client:" + framework_base.CHECKOUT_FILE

Map = collections.namedtuple(
    "Map", "depends core everything smoke ignored narrow dir areas modules "
    "uses", defaults=([], [], [], None, [], {}, {}))
# A helper module that reads client files: its stem, READS, USES ({function:
# (kinds, argument index)}), FIXED ({name: ((kind, value), ...)}), NOT_TABLE
# (names that are no part of the table) and its top-level constants.
Module = collections.namedtuple("Module",
                                "stem reads uses fixed consts plain")
ANY = ("*", "*", False)  # A use that may name any token.
PLAIN = ("", "", False)  # A use that names none.
CLIENT_DIR = "client:client/"
Scope = collections.namedtuple(
    "Scope", "features reasons everything unmatched ignored skipped unplaced",
    defaults=([], [], []))

BULLET = re.compile(r"^- `([^`]+)`")
NARROW = re.compile(r"^- `([^`#]+)#([^`]+)`\s*(.*)$")
IMPORT = re.compile(r"^\s*(?:import|from)\s+(\w+)", re.M)


def section_items(text, heading):
    """The backticked text that starts each bullet of the section |heading|
    (a "## " line) of the markdown |text|."""
    items, inside = [], False
    for line in text.split("\n"):
        if line.startswith("## "):
            inside = line[3:].strip() == heading
        elif inside:
            match = BULLET.match(line)
            if match:
                items.append(match.group(1))
    return items


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def check_patterns(patterns, where):
    for pattern in patterns:
        if pattern.split(":", 1)[0] not in REPOS or ":" not in pattern:
            raise ValueError("%s: %r does not start with client: or "
                             "framework:" % (where, pattern))
    return patterns


def narrow_rules(text, ids):
    """(file pattern, function globs, feature ids) of each bullet of the
    section "Narrow by function"."""
    rules, inside = [], False
    for line in text.split("\n"):
        if line.startswith("## "):
            inside = line[3:].strip() == "Narrow by function"
        elif inside:
            match = NARROW.match(line)
            if match:
                names = [n.strip() for n in match.group(3).split(",")
                         if n.strip()]
                if not names or ("*" in names and len(names) > 1):
                    raise ValueError("README.md: the narrow rule %r needs "
                                     "feature ids or a single *" %
                                     match.group(1))
                for name in names:
                    if name not in ids and name != "*":
                        raise ValueError("README.md: the narrow rule %r "
                                         "names %r, which is no feature" %
                                         (match.group(1), name))
                rules.append((match.group(1).split("|"),
                              [g.strip() for g in match.group(2).split(",")],
                              names))
    check_patterns([p for rule in rules for p in rule[0]], "README.md")
    return rules


def files_by_feature(text, ids, section="Files by feature"):
    """(file pattern, feature ids) of each bullet of the section "Files by
    feature": a file that no feature file lists, and who needs it."""
    found, inside = [], False
    for line in text.split("\n"):
        if line.startswith("## "):
            inside = line[3:].strip() == section
        elif inside:
            match = re.match(r"^- `([^`#]+)`\s*(.*)$", line)
            if match:
                names = [n.strip() for n in match.group(2).split(",")
                         if n.strip()]
                for name in names:
                    if name not in ids:
                        raise ValueError("README.md: %r names %r, which is "
                                         "no feature" % (match.group(1),
                                                         name))
                found.append((match.group(1), names))
    check_patterns([f[0] for f in found], "README.md")
    return found


def own_files(features_dir, feature):
    """The drive file of |feature| and every helper module it imports,
    transitively, as client: paths."""
    seen, todo = [], [feature]
    while todo:
        name = todo.pop()
        path = os.path.join(features_dir, name + ".py")
        if name in seen or not os.path.exists(path):
            continue
        seen.append(name)
        todo += IMPORT.findall(read(path))
    return ["client:" + FEATURES_REL + name + ".py" for name in sorted(seen)]


def load_map(features_dir):
    """Reads the feature map in |features_dir|."""
    readme = read(os.path.join(features_dir, "README.md"))
    depends = {}
    for name in sorted(os.listdir(features_dir)):
        if name.endswith(".md") and name != "README.md":
            depends[name[:-3]] = check_patterns(
                section_items(read(os.path.join(features_dir, name)),
                              "Depends on"), name) + own_files(
                                  features_dir, name[:-3])
    for pattern, names in files_by_feature(readme, depends):
        for name in names:
            depends[name].append(pattern)
    core = section_items(readme, "Core set")
    smoke = section_items(readme, "Smoke set")
    for section, ids in (("core", core), ("smoke", smoke)):
        for feature in ids:
            if feature not in depends:
                raise ValueError("README.md: the %s set names %r, which has "
                                 "no feature file" % (section, feature))
    everything = check_patterns(
        section_items(readme, "Run everything when these change"),
        "README.md")
    ignored = check_patterns(
        section_items(readme, "Changes nothing in the binary"), "README.md")
    modules = load_modules(features_dir)
    return Map(depends, core, everything, smoke, ignored,
               narrow_rules(readme, depends), features_dir,
               files_by_feature(readme, depends, "Areas of files"),
               modules, feature_uses(features_dir, depends, modules))


def top_constants(tree):
    """{name: str or int} of the constants assigned at the top level of
    |tree| (also `A, B = "a", "b"`)."""
    found = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target, value = node.targets[0], node.value
        pairs = []
        if isinstance(target, ast.Name):
            pairs = [(target, value)]
        elif isinstance(target, ast.Tuple) and isinstance(
                value, ast.Tuple) and len(target.elts) == len(value.elts):
            pairs = list(zip(target.elts, value.elts))
        for name, constant in pairs:
            if isinstance(name, ast.Name) and isinstance(
                    constant, ast.Constant) and isinstance(
                        constant.value, (str, int)):
                found[name.id] = constant.value
    return found


def as_kinds(kinds):
    return (kinds,) if isinstance(kinds, str) else tuple(kinds)


def load_modules(features_dir):
    """{stem: Module} of the helper modules in |features_dir| that declare
    READS at their top level."""
    modules = {}
    for name in sorted(os.listdir(features_dir)):
        if not name.endswith(".py") or name.endswith("_test.py"):
            continue
        try:
            tree = ast.parse(read(os.path.join(features_dir, name)))
        except SyntaxError:
            continue  # Not a module of ours; the drive file's run says so.
        declared = {}
        for node in tree.body:
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and \
                    isinstance(node.targets[0], ast.Name) and \
                    node.targets[0].id in ("READS", "USES", "FIXED",
                                           "NOT_TABLE"):
                declared[node.targets[0].id] = ast.literal_eval(node.value)
        if "READS" not in declared:
            continue
        modules[name[:-3]] = Module(
            name[:-3], tuple(declared["READS"]),
            {n: (as_kinds(k), i) for n, (k, i) in
             declared.get("USES", {}).items()},
            {n: tuple(t) for n, t in declared.get("FIXED", {}).items()},
            top_constants(tree), frozenset(declared.get("NOT_TABLE", ())))
    return modules


def resolve(node, constants, aliases, modules):
    """(text, is a prefix) of the argument |node| of a use of a module, or
    ("*", False) when it is not a literal this can read: a string or a
    number, a constant of the file or of a module (`appmenu.MANAGE`), a
    literal followed by anything (`"Control_L+" + letter`: a prefix)."""
    if isinstance(node, ast.Constant) and isinstance(node.value, (str, int)):
        return str(node.value), False
    if isinstance(node, ast.Name) and node.id in constants:
        return str(constants[node.id]), False
    if isinstance(node, ast.Attribute) and isinstance(
            node.value, ast.Name) and aliases.get(node.value.id, (0, 1))[
                1] is None:
        module = modules[aliases[node.value.id][0]]
        if node.attr in module.consts:
            return str(module.consts[node.attr]), False
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
        left = resolve(node.left, constants, aliases, modules)
        if left[0] != "*" and not left[1]:
            return left[0], True
    return "*", False


def module_uses(tree, modules):
    """{stem: {(kind, value, is a prefix)}} of how the code of |tree| uses
    the modules: the tokens its calls and names stand for, and ANY for a use
    this cannot read (the module passed on, `import *`)."""
    aliases, found = {}, collections.defaultdict(set)
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for name in node.names:
                if name.name in modules:
                    aliases[name.asname or name.name] = (name.name, None)
        elif isinstance(node, ast.ImportFrom) and node.module in modules:
            for name in node.names:
                if name.name == "*":
                    found[node.module].add(ANY)
                else:
                    aliases[name.asname or name.name] = (node.module,
                                                         name.name)
    if not aliases:
        return found
    constants = top_constants(tree)

    def reference(node):
        """(stem, name of the module's attribute) of a reference to a
        module's name, else None."""
        if isinstance(node, ast.Attribute) and isinstance(
                node.value, ast.Name) and aliases.get(
                    node.value.id, (0, 1))[1] is None:
            return aliases[node.value.id][0], node.attr
        if isinstance(node, ast.Name) and aliases.get(
                node.id, (0, None))[1] is not None:
            return aliases[node.id]
        return None

    def use(stem, attribute, call):
        module = modules[stem]
        if attribute in module.uses:
            kinds, index = module.uses[attribute]
            argument = None
            if call is not None and len(call.args) > index and not any(
                    isinstance(a, ast.Starred) for a in call.args):
                argument = call.args[index]
            value = ("*", False) if argument is None else resolve(
                argument, constants, aliases, modules)
            for kind in kinds:
                found[stem].add((kind, value[0], value[1]))
        for kind, value in module.fixed.get(attribute, ()):
            found[stem].add((kind, value, False))
        if attribute in module.plain:
            found[stem].add(PLAIN)  # A selector or a path, not the table.
        elif attribute not in module.uses and attribute not in module.fixed:
            # A call of another function (open_menu) names nothing but still
            # runs the module's own check; a bare name (a table the module
            # keeps, CHORDS) may be read for anything.
            found[stem].add(PLAIN if call is not None else ANY)

    handled = set()
    for node in ast.walk(tree):
        if isinstance(node, ast.Call):
            ref = reference(node.func)
            if ref:
                handled.add(id(node.func))
                use(ref[0], ref[1], node)
    for node in ast.walk(tree):
        if id(node) in handled:
            continue
        ref = reference(node)
        if ref:
            use(ref[0], ref[1], None)
    based = {id(n.value) for n in ast.walk(tree) if isinstance(
        n, ast.Attribute) and isinstance(n.value, ast.Name)}
    for node in ast.walk(tree):
        if isinstance(node, ast.Name) and id(node) not in based and \
                aliases.get(node.id, (0, 1))[1] is None and \
                node.id in aliases:
            found[aliases[node.id][0]].add(ANY)  # The module itself passed.
    return found


def feature_uses(features_dir, features, modules):
    """{feature: {stem: {use}}} of the modules the files of each feature
    (its drive file and the helpers it imports) use."""
    out = {}
    if not modules:
        return out
    for feature in features:
        merged = collections.defaultdict(set)
        for path in own_files(features_dir, feature):
            name = path.rsplit("/", 1)[1][:-3]
            if name in modules:
                continue
            try:
                tree = ast.parse(read(os.path.join(features_dir,
                                                   name + ".py")))
            except SyntaxError:
                continue
            for stem, uses in module_uses(tree, modules).items():
                merged[stem] |= uses
        if merged:
            out[feature] = dict(merged)
    return out


def load_code(features_dir, stem):
    """The module |stem| of |features_dir|, imported for its parser; the
    modules it imports from there are not left in sys.modules."""
    local = {n[:-3] for n in os.listdir(features_dir) if n.endswith(".py")}
    saved = {n: sys.modules.pop(n) for n in list(sys.modules) if n in local}
    path = [features_dir, os.path.dirname(os.path.abspath(__file__))]
    sys.path[:0] = path
    try:
        spec = importlib.util.spec_from_file_location(
            stem, os.path.join(features_dir, stem + ".py"))
        module = importlib.util.module_from_spec(spec)
        sys.modules[stem] = module
        spec.loader.exec_module(module)
        return module
    finally:
        for entry in path:
            sys.path.remove(entry)
        for name in local:
            sys.modules.pop(name, None)
        sys.modules.update(saved)


def module_tokens(feature_map, info, ends, ranged, changed):
    """The tokens of what the change of |changed| (a file |info| reads)
    differs in, or None when it cannot be told: no range gave both ends of
    every file the module reads, or the module says so."""
    paths = [CLIENT_DIR + name for name in info.reads]
    if changed not in ranged or any(
            ends.get(p) is None for p in paths):
        return None
    try:
        code = load_code(feature_map.dir, info.stem)
        tokens = code.changes(tuple(ends[p][0] for p in paths),
                              tuple(ends[p][1] for p in paths))
        canonical = getattr(code, "canonical", lambda kind, value: value)
    except Exception:  # pylint: disable=broad-except
        return None  # A module that cannot be run says nothing: fail safe.
    return None if tokens is None else (tokens, canonical)


def token_matches(use, token, canonical):
    kind, value, prefix = use
    if kind == "*":
        return True
    if kind != token[0]:
        return False
    if value == "*":
        return True
    value = canonical(kind, value)
    return token[1].startswith(value) if prefix else token[1] == value


def module_hits(feature_map, path, ends, ranged, cache):
    """None when no helper module reads |path|, else {feature: detail}: the
    features whose files use what differs in |path|, and what selected
    them."""
    readers = [m for m in feature_map.modules.values()
               if path in [CLIENT_DIR + n for n in m.reads]]
    if not readers:
        return None
    hits = {}
    for info in readers:
        if info.stem not in cache:
            cache[info.stem] = module_tokens(feature_map, info, ends, ranged,
                                             path)
        found = cache[info.stem]
        for feature, by_module in feature_map.uses.items():
            uses = by_module.get(info.stem)
            if not uses:
                continue
            if found is None:
                hits.setdefault(feature, set()).add("any change: not "
                                                    "attributed")
                continue
            tokens, canonical = found
            matched = {"%s:%s" % t for t in tokens
                       if any(token_matches(u, t, canonical) for u in uses)}
            if matched:
                hits.setdefault(feature, set()).update(matched)
    return {f: ",".join(sorted(d)) for f, d in hits.items()}


def pattern_regex(pattern):
    out = []
    for part in re.split(r"(\*\*/|\*\*|\*)", pattern):
        if part == "**/":
            out.append("(?:.*/)?")
        elif part == "**":
            out.append(".*")
        elif part == "*":
            out.append("[^/]*")
        else:
            out.append(re.escape(part))
    return re.compile("".join(out) + r"\Z")


def matches(patterns, changed):
    """Whether a pattern matches |changed|. A pattern for a .cc file also
    covers the header beside it: a header changes with its source."""
    return any(pattern_regex(p).match(changed) or (
        p.endswith(".cc") and pattern_regex(p[:-3] + ".h").match(changed))
        for p in patterns)


def narrowed(feature_map, path, hunks):
    """(features, unplaced names) for |path| from the narrow rules, or None
    when no rule is for |path| or a hunk has no name (a member, an include:
    the whole file counts then). Each hunk selects the features of the rules
    its function names match; a name no rule places is "unplaced" and
    selects the file's area (README "Areas of files", else the features that
    list the file)."""
    rules = [r for r in feature_map.narrow if matches(r[0], path)]
    if not rules or not hunks or any(not names for names in hunks):
        return None
    found, unplaced = [], []
    for names in hunks:
        for name in names:
            hit = [r for r in rules
                   if any(fnmatch.fnmatchcase(name, g) for g in r[1])]
            if hit:
                for rule in hit:
                    found += (list(feature_map.depends) if rule[2] == ["*"]
                              else rule[2])
                continue
            unplaced.append("%s::%s" % (path, name))
            area = [f for pattern, ids in feature_map.areas
                    if matches([pattern], path) for f in ids]
            found += area or [
                f for f, patterns in feature_map.depends.items()
                if matches(patterns, path)]
    return sorted(set(found)), unplaced


def used_names(tree, names):
    """|names| plus the top-level functions of |tree| that use one of them,
    again and again until nothing is added."""
    names = set(names)
    uses = {node.name: {n.id for n in ast.walk(node)
                        if isinstance(n, ast.Name)} |
            {n.attr for n in ast.walk(node) if isinstance(n, ast.Attribute)}
            for node in tree.body if isinstance(node, ast.FunctionDef)}
    grew = True
    while grew:
        grew = False
        for name, used in uses.items():
            if name not in names and used & names:
                names.add(name)
                grew = True
    return names


def helper_users(feature_map, path, hunks):
    """The features that use what the hunks of the helper module |path|
    change, or None when |path| is no helper module of the features or a
    hunk has no name (every feature importing it counts then)."""
    if not (feature_map.dir and path.startswith("client:" + FEATURES_REL)
            and path.endswith(".py") and hunks
            and all(hunks)):
        return None
    local = os.path.join(feature_map.dir, path.rsplit("/", 1)[1])
    if not os.path.exists(local):
        return None
    stem = os.path.basename(local)[:-3]
    if stem in feature_map.depends:  # A feature's own drive file.
        return [stem]
    names = used_names(ast.parse(read(local)), {n for h in hunks for n in h})
    pattern = re.compile(r"\b(?:%s)\b" % "|".join(
        re.escape(n) for n in sorted(names)))
    users = []
    importers = [f for f, patterns in feature_map.depends.items()
                 if path in patterns]
    for feature, patterns in feature_map.depends.items():
        if path not in patterns:
            continue
        own = [p for p in patterns
               if p.startswith("client:" + FEATURES_REL) and p != path]
        if any(pattern.search(read(os.path.join(
                feature_map.dir, p.rsplit("/", 1)[1]))) for p in own
               if os.path.exists(os.path.join(
                   feature_map.dir, p.rsplit("/", 1)[1]))):
            users.append(feature)
    return sorted(users) or importers  # Nobody uses it: fail safe.


def scope(feature_map, changed, hunks=None, framework_covered=False,
          ends=None, ranged=()):
    """The features to re-run for the |changed| files (REPO:PATH each).
    |hunks| maps a changed file to the function names of each of its hunks
    (hunks_in()); |framework_covered| says a framework range was given too,
    so that a changed framework.lock adds nothing of its own. |ends| maps a
    client file a helper module reads to its (old, new) text, None for a
    missing end, and |ranged| are the changed files that came from a range
    (a path given alone has no ends: every feature using the module)."""
    check_patterns(changed, "changed file")
    hunks, ends, ranged, cache = hunks or {}, ends or {}, set(ranged), {}
    reasons, everything, unmatched, ignored = {}, [], [], []
    unplaced = []
    for path in changed:
        lock_keys = {n for names in hunks.get(path, []) for n in names}
        if path == LOCK_PATH and lock_keys and lock_keys <= (
                {"comment", "linux_shell_abi_version"}):
            ignored.append(path)  # Only the shell interface version: the
            continue              # framework itself did not change.
        if path == LOCK_PATH and framework_covered and lock_keys and (
                "abi_version" in lock_keys):
            everything.append(path)  # The shared ABI changed.
            for feature in feature_map.depends:
                reasons.setdefault(feature, []).append(path)
            continue
        if path == LOCK_PATH and framework_covered and lock_keys and (
                lock_keys <= {"commit", "comment", "linux_shell_abi_version"}):
            ignored.append(path)  # The framework range says what changed.
            continue
        if path == CHECKOUT_PATH and framework_covered and lock_keys and (
                lock_keys <= {"commit", "comment"}):
            ignored.append(path)  # The framework range says what changed.
            continue
        if matches(feature_map.ignored, path):
            ignored.append(path)
            continue
        derived = module_hits(feature_map, path, ends, ranged, cache)
        hit = narrowed(feature_map, path, hunks.get(path))
        if hit is not None:
            hit, more = hit
            unplaced += more
        else:
            hit = helper_users(feature_map, path, hunks.get(path))
        if hit is not None:
            # Every hunk lies in functions with a rule of their own, or in
            # a helper at places some features use (maybe none).
            if not hit:
                continue
        elif matches(feature_map.everything, path):
            everything.append(path)
            hit = list(feature_map.depends)
        else:
            hit = [f for f, patterns in feature_map.depends.items()
                   if matches(patterns, path)]
            if not hit:  # No feature lists it: its area, if it has one.
                hit = sorted({f for pattern, ids in feature_map.areas
                              if matches([pattern], path) for f in ids})
        if derived is not None:
            for feature, detail in sorted(derived.items()):
                reasons.setdefault(feature, []).append(
                    "%s[%s]" % (path, detail))
        if not hit and derived is None:
            unmatched.append(path)
            for feature in feature_map.depends:
                reasons.setdefault(feature, []).append(
                    "no rule matches %s" % path)
            continue
        for feature in hit:
            reasons.setdefault(feature, []).append(path)
    if reasons:  # Something that could change the binary changed.
        for feature in feature_map.smoke:
            reasons.setdefault(feature, []).insert(0, "smoke")
    for feature in feature_map.core:
        reasons.setdefault(feature, []).insert(0, "core")
    features = feature_map.core + sorted(set(reasons) - set(feature_map.core))
    skipped = sorted(set(feature_map.depends) - set(features))
    return Scope(features, reasons, everything, unmatched, ignored, skipped,
                 unplaced)


NOT_NAMES = {"return", "else", "throw", "delete", "new", "case", "goto",
             "using", "typedef", "co_return", "if", "while", "for", "switch"}
PY_ASSIGN = re.compile(r"^[+-]([A-Za-z_]\w*)\s*=[^=]")
PY_KEY = re.compile(r"^[+-]\s+[\"'](\w+)[\"']\s*:")
PY_ATTRIBUTE = re.compile(r"^[+-]\s+self\.(\w+)\s*=[^=]")
JSON_KEY = re.compile(r"^[+-]\s*\"(\w+)\"\s*:")
CONTEXT_NAME = re.compile(r"(\w+)\s*\(")
DECLARATION = re.compile(
    r"^[+-](?P<indent> {0,2})(?P<type>(?:[\w:<>,*&\[\]]+[ \t]+)+)"
    r"[*&]*(?:\w+::)*(?P<name>\w+)\(")


TYPE_DEFINITION = re.compile(r"^[+-](?:struct|class|enum(?: class)?)\s+(\w+)")
CONSTANT = re.compile(r"^[+-](?:static\s+|inline\s+)?(?:constexpr|const)\s+"
                      r"[\w:<>*&\s]*?\b(\w+)\s*(?:=|\[|\{)")
INCLUDE = re.compile(r"^[+-]#\s*(include|if|ifdef|ifndef|define|endif)\b")
MEMBER = re.compile(
    r"^[+-] {2,4}[\w:<>,*&]+(?:[ \t]+[\w:<>,*&]+)*?[ \t*&](\w+)"
    r"\s*(?:=[^;(]*|\{[^;(]*\})?;")
QUALIFIED = re.compile(r"^[+-](?:\w+::)+~?(\w+)\(")
QUIET_LINE = re.compile(r"^[+-](?:\s*|\}.*|//.*|/\*.*|\*.*|#.*|namespace.*|"
                        r"\s.*)$")
STRUCT_CONTEXT = re.compile(r"\s*(class|struct)\b")


def hunk_names(context, changed_lines, header, python=False,
               json_file=False):
    """The names of the functions a hunk touches: the function its header
    line (git's own guess) sits in, and every function a changed line
    defines or declares (column 0 of a .cc file, column 0 or 2 of a header:
    a nested statement is not a definition)."""
    names = []
    if "(" in context and not re.match(
            r"\s*(class|struct|namespace|enum|template|union)\b", context):
        found = CONTEXT_NAME.search(context)
        if found and found.group(1) not in NOT_NAMES:
            names.append(found.group(1))
    in_struct = bool(STRUCT_CONTEXT.match(context))
    for line in changed_lines:
        if not python and not json_file:
            for pattern in (TYPE_DEFINITION, CONSTANT):
                found = pattern.match(line)
                if found:
                    names.append(found.group(1))
            if INCLUDE.match(line):
                names.append("include")
            if header:
                member = MEMBER.match(line)
                if member and line[1:].split()[0] not in NOT_NAMES:
                    names.append(member.group(1))
        if json_file:
            key = JSON_KEY.match(line)
            if key:
                names.append(key.group(1))
        if python:
            for pattern in (PY_ASSIGN, PY_KEY, PY_ATTRIBUTE):
                assign = pattern.match(line)
                if assign:
                    names.append(assign.group(1))
        if not python and not json_file:
            before = len(names)
            qualified = QUALIFIED.match(line)
            if qualified:
                names.append(qualified.group(1))
            elif not QUIET_LINE.match(line) and not DECLARATION.match(line) \
                    and not any(p.match(line) for p in (
                        TYPE_DEFINITION, CONSTANT)):
                names.append("file-scope")  # Code outside any function.
            del before
        found = DECLARATION.match(line)
        if not found:
            continue
        if found.group("indent") and not (header or in_struct):
            continue
        first = found.group("type").split()[0]
        if first not in NOT_NAMES:
            names.append(found.group("name"))
    return list(dict.fromkeys(names))


def parse_hunks(diff):
    """{path: [names of each hunk]} of a `git diff -U0` text."""
    result, path, hunk = {}, None, None
    for line in diff.split("\n"):
        if line.startswith("diff --git "):
            path, hunk = None, None
        elif line.startswith("+++ b/"):
            path = line[6:]
            result.setdefault(path, [])
        elif line.startswith("+++ ") or line.startswith("--- "):
            continue
        elif line.startswith("@@") and path:
            context = (line.split("@@", 2)[2].strip()
                       if line.count("@@") >= 2 else "")
            hunk = (context, [])
            result[path].append(hunk)
        elif hunk and line and line[0] in "+-":
            hunk[1].append(line)
    return {p: [hunk_names(c, lines, p.endswith((".h", ".hpp")),
                           p.endswith(".py"), p.endswith((".lock", ".json")))
                for c, lines in hunks]
            for p, hunks in result.items()}


def diff_of(repo, git_range):
    result = subprocess.run(
        ["git", "-C", repo, "-c", "core.quotePath=false", "diff", "-U0",
         "--no-renames", git_range],
        capture_output=True, text=True, check=False)
    if result.returncode != 0:
        sys.exit("verify_scope: git diff %s in %s failed: %s" %
                 (git_range, repo, result.stderr.strip()))
    return result.stdout


def changed_in(repo, name, git_range):
    """REPO:PATH of each file |git_range| changes in the repository |repo|,
    and, for each, the names of the functions of its hunks."""
    result = subprocess.run(
        ["git", "-C", repo, "-c", "core.quotePath=false", "diff",
         "--name-only", "--no-renames", git_range],
        capture_output=True, text=True, check=False)
    if result.returncode != 0:
        sys.exit("verify_scope: git diff %s in %s failed: %s" %
                 (git_range, repo, result.stderr.strip()))
    names = [p for p in result.stdout.split("\n") if p]
    if ".." not in git_range:  # A ref against the working tree.
        other = subprocess.run(
            ["git", "-C", repo, "-c", "core.quotePath=false", "ls-files",
             "--others", "--exclude-standard"],
            capture_output=True, text=True, check=False)
        names += [p for p in other.stdout.split("\n") if p]
    files = ["%s:%s" % (name, p) for p in names]
    hunks = {"%s:%s" % (name, p): h for p, h in
             parse_hunks(diff_of(repo, git_range)).items()}
    return files, hunks


def range_ends(repo, git_range, paths):
    """{REPO:PATH: (text at the start, text at the end)} of |paths| (client:
    paths) for the client range |git_range|; a ref alone is read against the
    working tree. None for a file missing at an end."""
    first, _, last = git_range.partition("..")
    ends = {}
    for path in paths:
        relative = path.split(":", 1)[1]

        def shown(ref):
            if ref is None:  # The working tree.
                try:
                    return read(os.path.join(repo, relative))
                except OSError:
                    return None
            result = subprocess.run(
                ["git", "-C", repo, "show", "%s:%s" % (ref, relative)],
                capture_output=True, text=True, check=False)
            return result.stdout if result.returncode == 0 else None

        ends[path] = (shown(first), shown(
            (last or "HEAD") if ".." in git_range else None))
    return ends


def locked_commit(repo, end):
    """The framework commit the client names at |end| (None: the working
    tree): the checkout description's "commit", or before the lock was
    split, framework.lock's; None when neither can be read. A past commit's
    files are read from git as text: framework_base reads only files on
    disk."""
    if end is None:  # The working tree: through framework_base.
        try:
            return framework_base.read_lock(
                os.path.join(repo, "framework.lock")).get("commit")
        except framework_base.FrameworkBaseError:
            pass  # A lock from before the split: read as text below.
    for rel in (framework_base.CHECKOUT_FILE, "framework.lock"):
        if end is None:
            try:
                text = read(os.path.join(repo, rel))
            except OSError:
                continue
        else:
            shown = subprocess.run(
                ["git", "-C", repo, "show", "%s:%s" % (end, rel)],
                capture_output=True, text=True, check=False)
            if shown.returncode:
                continue
            text = shown.stdout
        try:
            commit = json.loads(text).get("commit")
        except (ValueError, AttributeError):
            return None
        if commit:
            return commit
    return None


def lock_range(repo, git_range):
    """The framework range A..B (locked_commit() at both ends) that the
    client range |git_range| (a single ref means: against the working tree)
    moves through, or None when the commit does not change in it or cannot
    be read at an end."""
    ends = git_range.split("..", 1)
    commits = [locked_commit(repo, end) for end in (
        (ends[0], ends[1] or "HEAD") if len(ends) == 2 else (ends[0], None))]
    if None in commits:
        return None
    return "%s..%s" % tuple(commits) if commits[0] != commits[1] else None


def framework_dir():
    try:
        return framework_base.chromium_src()
    except framework_base.FrameworkBaseError as error:
        sys.exit("verify_scope: %s" % error)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("changed", nargs="*", metavar="REPO:PATH")
    parser.add_argument("--client-range", metavar="A..B")
    parser.add_argument("--framework-range", metavar="A..B")
    parser.add_argument("--client-repo", default=REPO_DIR)
    parser.add_argument("--framework-repo",
                        help="default: the framework's checkout")
    parser.add_argument("--features", default=FEATURES_DIR)
    parser.add_argument("--ids", action="store_true",
                        help="print the feature ids alone, on one line")
    args = parser.parse_args()
    changed, hunks = list(args.changed), {}
    ranged, notes = set(), []
    if args.client_range and not args.framework_range:
        derived = lock_range(args.client_repo, args.client_range)
        if derived:
            args.framework_range = derived
            notes.append("# framework range from the locked commits: %s" %
                         derived)
    for name, repo, git_range in (
            ("client", args.client_repo, args.client_range),
            ("framework", args.framework_repo or (
                args.framework_range and framework_dir()),
             args.framework_range)):
        if git_range:
            files, found = changed_in(repo, name, git_range)
            changed += files
            hunks.update(found)
            if name == "client":
                ranged.update(files)
    try:
        feature_map = load_map(args.features)
        ends = range_ends(args.client_repo, args.client_range, sorted(
            {CLIENT_DIR + n for m in feature_map.modules.values()
             for n in m.reads})) if args.client_range else {}
        result = scope(feature_map, changed, hunks,
                       framework_covered=bool(args.framework_range),
                       ends=ends, ranged=ranged)
    except ValueError as error:
        sys.exit("verify_scope: %s" % error)
    for note in notes:
        print(note, file=sys.stderr if args.ids else sys.stdout)
    if not feature_map.depends:
        print("# nothing to verify yet: the feature map has no feature",
              file=sys.stderr if args.ids else sys.stdout)
    if args.ids:
        print(" ".join(result.features))
        return
    for feature in result.features:
        print("%s\t%s" % (feature, " ".join(result.reasons[feature])))
    if result.unplaced:
        print("# unplaced (function no rule names; its file's area was "
              "selected): %s" % " ".join(result.unplaced))
    if result.ignored:
        print("# changes nothing in the binary: %s" %
              " ".join(result.ignored))
    if result.unmatched:
        print("# no rule matches, everything selected: %s" %
              " ".join(result.unmatched))


if __name__ == "__main__":
    main()
