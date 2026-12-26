#pragma once

#include "shared/json.h"
#include "shared/win_handle.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mt::clip {

struct Content {
    std::string text, html, rtf, image;
    std::vector<std::string> files;
    bool empty() const { return text.empty() && image.empty() && files.empty(); }
    std::string kind() const { return !files.empty() ? "files" : !text.empty() ? "text" : image.empty() ? "" : "image"; }
    bool operator==(const Content&) const = default;
};

struct Item {
    std::string id, kind, preview, source, hash;
    std::int64_t time = 0, size = 0;
    int count = 0;
    bool pinned = false, rich = false;
};

struct Limits {
    int items = 300, days = 30, megabytes = 200;
};

bool fits(const Content& content, const Limits& limits);
Limits limitsFrom(const Json& settings);
std::filesystem::path storeFolder();
std::int64_t unixNow();
std::optional<std::string> protect(std::string_view data);
std::optional<std::string> unprotect(std::string_view data);

class Store {
public:
    explicit Store(std::filesystem::path folder);
    bool ready() const { return ready_; }
    const std::vector<Item>& items() const { return items_; }
    bool reload();
    bool add(const Content& content, std::string source, const Limits& limits, std::string_view thumbnail = {}, std::int64_t now = unixNow());
    std::optional<Content> content(std::string_view id) const;
    std::optional<std::string> thumbnail(std::string_view id) const;
    bool pin(std::string id, bool value);
    bool remove(const std::vector<std::string>& ids);
    bool clear(bool withPinned = false);
    bool touch(std::string id, std::int64_t now = unixNow());
    bool prune(const Limits& limits, std::int64_t now = unixNow());
    bool queue(std::vector<std::string> ids, std::int64_t now = unixNow());
    std::optional<std::string> nextQueued();
    bool dropQueued(std::string id, std::size_t* left = nullptr);

private:
    class Lock;
    bool read();
    bool write() const;
    void apply(const Limits& limits, std::int64_t now);
    bool sweep() const;
    std::filesystem::path folder_;
    std::vector<Item> items_;
    std::vector<std::string> queue_;
    std::int64_t queued_ = 0;
    bool ready_ = false;
};

bool matches(const Item& item, std::string_view filter, std::wstring_view query);

}
