#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace storage {
using Bytes = std::uint64_t;
enum class Health { ready, read_only, suspect, offline };

// 盘重新接入后，原来的设备路径可能指向另一块盘。
struct Identity {
    std::string media_id;
    std::string fs_uuid;
    std::uint64_t generation;  // 隔离后重新接入时更新代次

    bool operator==(const Identity &other) const {
        return media_id == other.media_id && fs_uuid == other.fs_uuid &&
               generation == other.generation;
    }
};

struct Status {
    Identity disk;
    Health health;
};

struct Part {
    Identity disk;
    std::string leaf;  // 聚合层生成的子文件名
};

// E01 至 E04。每次操作都重新核对盘的身份。
// 按约定长度完成或抛出带错误码的异常。一次失败的写入
// 可能已写入部分数据，读取时只能使用已确认的连续范围。
class Branch {
public:
    virtual ~Branch() = default;
    virtual Status probe() const = 0;
    virtual void create(const Part &part) = 0;  // 独占创建并同步父目录
    virtual void discard(const Part &part) = 0;
    virtual void write_at(const Part &part, Bytes offset, std::string_view data) = 0;
    virtual std::string read_at(const Part &part, Bytes offset, Bytes count) const = 0;
    virtual void sync(const Part &part) = 0;  // 同步单个文件
};

struct Handle {
    std::string name;
    std::uint64_t version;  // 本文件的布局版本
};
struct File {
    Handle handle;
    Bytes unit;
    std::vector<Part> parts;  // 按建文件时选定的顺序排列
    Bytes committed = 0;      // 从文件开头起已确认的连续字节数
};
struct Slice {
    std::size_t index;
    Bytes physical;           // 子文件内的字节偏移
    Bytes logical;
    Bytes count;
};

struct Grant {
    std::string owner;
    bool can_write;
};
struct Receipt {
    std::uint64_t request_id;
    Bytes prefix;
    bool repeated;
};
}  // namespace storage
