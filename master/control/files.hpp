#pragma once
#include "master/metadata/catalog.hpp"
#include <mutex>

namespace storage {
// 一个 Files 管理一份任务目录。所有入口共用一把锁，逐次处理追加和查询。
class Files {
public:
    explicit Files(std::vector<Branch *> pool); // 临时模式，供布局和接口演示使用
    Files(std::vector<Branch *> pool, const std::string &task_dir, metadata::Start mode);
    Handle create(const Grant &actor, const std::string &name, Bytes unit, std::size_t width);
    Handle open(const Grant &actor, const std::string &name) const;
    File stat(const Grant &actor, const Handle &handle) const;
    std::vector<Handle> list(const Grant &actor) const;
    Receipt append(const Grant &actor, const Handle &handle, std::uint64_t request_id,
                   Bytes offset, std::string_view data);
    std::string read(const Grant &actor, const Handle &handle, Bytes offset, Bytes count) const;

    // F05 查询原请求。confirmed_bytes 始终取查询时整份文件的进度。
    struct WriteProgress {
        std::uint64_t target_request_id;
        Bytes file_offset_bytes;
        Bytes byte_count;
        bool committed;
        Bytes confirmed_bytes;
        int last_error;
        std::string failure_stage; // write_at 或 sync，未记录报错时为空
        std::string failed_media_id;
    };
    WriteProgress query_write(const Grant &actor, const Handle &handle,
                              std::uint64_t target_request_id) const;
    WriteProgress sync_to(const Grant &actor, const Handle &handle,
                          std::uint64_t target_request_id) const;
private:
    using Entry = metadata::Entry;
    using Request = metadata::Request;
    const Entry &lookup(const Grant &actor, const Handle &handle) const;
    Branch &resolve(const Part &part) const;
    void save();
    void verify_restored() const;
    std::vector<Branch *> pool_;
    mutable std::mutex lock_;
    metadata::Table catalog_;
    std::optional<metadata::Store> store_;
};
}  // namespace storage
