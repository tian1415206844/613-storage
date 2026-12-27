#pragma once

#include "interfaces/storage.hpp"
#include <map>
#include <optional>

namespace storage::metadata {
// 一份任务目录只允许一个写入者。新建和恢复分开，避免清单丢失时误建空目录。
enum class Start { create, reopen };
struct Request {
    Bytes offset;
    Bytes count;
    std::string digest;  // 只存内容摘要，原始数据由各分支保存
    bool published;
    int last_error;      // 最近一次已记录的错误，0 也可能表示还没收到结果
    std::string failure_stage;
    std::string failed_media_id;
};
struct Entry {
    File file;
    std::string owner;
    std::map<std::uint64_t, Request> requests;
    std::optional<std::uint64_t> pending;
};
using Table = std::map<std::string, Entry>;

std::string digest(std::string_view data);
std::string child_name(const std::string &name, unsigned index, unsigned width);
bool valid_name(const std::string &name);

class Store {
public:
    explicit Store(const std::string &directory);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    Table start(Start mode);
    void save(const Table &table);
    void check() const;
    bool uncertain() const { return uncertain_; }
private:
    int dir_;
    std::uint64_t sequence_ = 0;
    bool uncertain_ = false;
};
}  // namespace storage::metadata
