// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_BOOKMARK_STORE_H_
#define CLIENT_TEST_FAKE_BOOKMARK_STORE_H_

#include <map>
#include <set>
#include <string>
#include <vector>

#include "client/bookmark_store.h"

namespace phi_client {

// A BookmarkStore in memory: one tree per (profile, Space), failing on
// demand, and every call recorded as text.
class FakeBookmarkStore : public BookmarkStore {
 public:
  bool Usable() const override { return usable; }
  std::vector<BookmarkNode> Nodes(const std::string& profile,
                                  const std::string& space) override {
    (void)profile;
    return trees[space];
  }
  std::string CreateBookmark(const std::string& profile,
                             const std::string& space,
                             const std::string& parent,
                             const std::string& url,
                             const std::string& title,
                             const FaviconBitmap* favicon) override {
    calls.push_back("create " + space + " [" + parent + "] " + url + " | " +
                    title + (favicon ? " +icon" : ""));
    if (!succeed || fail_bookmarks) {
      return "";
    }
    BookmarkNode node;
    node.guid = "B" + std::to_string(++counter);
    node.parent = parent;
    node.title = title.empty() ? url : title;
    node.url = url;
    Add(space, node);
    return node.guid;
  }
  std::string CreateSplitBookmark(const std::string& profile,
                                  const std::string& space,
                                  const BookmarkNode& node,
                                  const FaviconBitmap* favicon) override {
    std::string call = "split " + space + " [" + node.parent + "] " + node.url +
                       " | " + node.title;
    for (const SplitPane& pane : node.panes) {
      call += " + " + pane.url + " | " + pane.title;
    }
    calls.push_back(call + " " + node.layout + (favicon ? " +icon" : ""));
    if (!succeed || fail_bookmarks) {
      return "";
    }
    BookmarkNode added = node;
    added.guid = "B" + std::to_string(++counter);
    added.title = node.title.empty() ? node.url : node.title;
    Add(space, added);
    return added.guid;
  }
  std::string CreateFolder(const std::string& profile,
                           const std::string& space,
                           const std::string& parent,
                           const std::string& title) override {
    calls.push_back("folder " + space + " [" + parent + "] " + title);
    if (!succeed) {
      return "";
    }
    BookmarkNode node;
    node.guid = "F" + std::to_string(++counter);
    node.parent = parent;
    node.title = title;
    node.folder = true;
    Add(space, node);
    return node.guid;
  }
  bool Rename(const std::string& guid, const std::string& title) override {
    calls.push_back("rename " + guid + " " + title);
    BookmarkNode* node = Find(guid);
    if (!succeed || !node) {
      return false;
    }
    node->title = title;
    return true;
  }
  bool UpdateUrl(const std::string& guid, const std::string& url) override {
    calls.push_back("url " + guid + " " + url);
    BookmarkNode* node = Find(guid);
    if (!succeed || !node) {
      return false;
    }
    node->url = url;
    return true;
  }
  bool Update(const std::string& guid,
              const std::string& title,
              const std::string& url) override {
    calls.push_back("update " + guid + " " + title + " | " + url);
    BookmarkNode* node = Find(guid);
    if (!succeed || fail_update || !node || url.empty()) {
      return false;
    }
    if (!title.empty()) {
      node->title = title;
    }
    node->url = url;
    return true;
  }
  bool SetSplitLayout(const std::string& guid,
                      const std::string& layout) override {
    calls.push_back("layout " + guid + " " + layout);
    BookmarkNode* node = Find(guid);
    if (!succeed || !node || node->panes.empty()) {
      return false;
    }
    node->layout = layout;
    return true;
  }
  bool Move(const std::string& /*profile*/,
            const std::string& guid,
            const std::string& parent) override {
    calls.push_back("move " + guid + " [" + parent + "]");
    BookmarkNode* found = Find(guid);
    if (!succeed || fail_move || !found) {
      return false;
    }
    for (auto& [key, tree] : trees) {
      for (auto it = tree.begin(); it != tree.end(); ++it) {
        if (it->guid == guid) {
          BookmarkNode node = *it;
          tree.erase(it);
          node.parent = parent;
          Add(key, node);
          return true;
        }
      }
    }
    return false;
  }
  bool Delete(const std::string& guid) override {
    calls.push_back("delete " + guid);
    if (!succeed || !Find(guid)) {
      return false;
    }
    std::set<std::string> gone = {guid};
    for (auto& [key, tree] : trees) {
      bool grew = true;
      while (grew) {
        grew = false;
        for (const BookmarkNode& node : tree) {
          if (gone.count(node.parent) && gone.insert(node.guid).second) {
            grew = true;
          }
        }
      }
      for (auto it = tree.begin(); it != tree.end();) {
        it = gone.count(it->guid) ? tree.erase(it) : it + 1;
      }
    }
    return true;
  }
  bool SetLastSeen(const std::string& guid) override {
    calls.push_back("seen " + guid);
    return succeed;
  }
  bool RootCollapsed(const std::string& space) override {
    return collapsed.count(space) > 0;
  }
  bool SetRootCollapsed(const std::string& space, bool value) override {
    calls.push_back(std::string(value ? "collapse " : "uncollapse ") + space);
    if (!succeed) {
      return false;
    }
    if (value) {
      collapsed.insert(space);
    } else {
      collapsed.erase(space);
    }
    return true;
  }
  std::set<std::string> ExpandedFolders() override { return expanded; }
  bool SetFolderExpanded(const std::string& guid, bool value) override {
    calls.push_back(std::string(value ? "expand " : "fold ") + guid);
    if (!succeed) {
      return false;
    }
    if (value) {
      expanded.insert(guid);
    } else {
      expanded.erase(guid);
    }
    return true;
  }

  std::map<std::string, std::string> SplitBookmarkBindings() override {
    return split_bindings;
  }
  bool SetSplitBookmarkBindings(
      const std::map<std::string, std::string>& bindings) override {
    ++split_binding_writes;
    if (!succeed) {
      return false;
    }
    split_bindings = bindings;
    return true;
  }

  // The nodes of a Space, for a test to set up: parents before children.
  std::vector<BookmarkNode>& Tree(const std::string& space,
                                  const std::string& profile = "P") {
    (void)profile;
    return trees[space];
  }

  std::map<std::string, std::vector<BookmarkNode>> trees;
  // The saved split bindings (split id -> guid) and how often they were
  // written.
  std::map<std::string, std::string> split_bindings;
  int split_binding_writes = 0;
  std::set<std::string> collapsed;
  std::set<std::string> expanded;
  bool succeed = true;
  bool usable = true;
  // Only CreateBookmark fails (a folder can still be made).
  bool fail_bookmarks = false;
  // Only Update or only Move fails.
  bool fail_update = false;
  bool fail_move = false;
  int counter = 0;
  std::vector<std::string> calls;

 private:
  void Add(const std::string& key, const BookmarkNode& node) {
    // At the end of its parent's subtree, which keeps parents first.
    std::vector<BookmarkNode>& tree = trees[key];
    size_t at = tree.size();
    if (!node.parent.empty()) {
      size_t parent_at = tree.size();
      for (size_t i = 0; i < tree.size(); ++i) {
        if (tree[i].guid == node.parent) {
          parent_at = i;
        }
      }
      at = parent_at == tree.size() ? tree.size() : parent_at + 1;
      std::set<std::string> inside = {node.parent};
      while (at < tree.size() && inside.count(tree[at].parent)) {
        inside.insert(tree[at].guid);
        ++at;
      }
    }
    tree.insert(tree.begin() + static_cast<std::ptrdiff_t>(at), node);
  }
  BookmarkNode* Find(const std::string& guid) {
    for (auto& [key, tree] : trees) {
      for (BookmarkNode& node : tree) {
        if (node.guid == guid) {
          return &node;
        }
      }
    }
    return nullptr;
  }
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_BOOKMARK_STORE_H_
