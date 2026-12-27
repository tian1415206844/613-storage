#include "master/control/files.hpp"
#include "master/aggregation/layout.hpp"

#include <algorithm>
#include <cerrno>
#include <set>
#include <system_error>

namespace storage {
namespace {
[[noreturn]] void reject(int code, const char *reason) {
    throw std::system_error(code, std::generic_category(), reason);
}
}  // namespace

Files::Files(std::vector<Branch *> pool) : pool_(std::move(pool)) {
    std::set<std::string> media, uuids;
    for (auto *branch : pool_) {
        if (!branch)
            reject(EINVAL, "null branch");
        const auto id = branch->probe().disk;
        if (id.media_id.empty() || id.fs_uuid.empty() ||
            !media.insert(id.media_id).second || !uuids.insert(id.fs_uuid).second)
            reject(EINVAL, "ambiguous branch identity");
    }
}

Files::Files(std::vector<Branch *> pool, const std::string &task_dir, metadata::Start mode)
    : Files(std::move(pool)) {
    store_.emplace(task_dir);
    catalog_ = store_->start(mode);
    // 全部记录校验完成后，调用方才能拿到这个对象。
    if (mode == metadata::Start::reopen) verify_restored();
}

void Files::save() {
    if (store_) store_->save(catalog_);
}

Branch &Files::resolve(const Part &part) const {
    for (auto *branch : pool_) {
        if (branch->probe().disk == part.disk)
            return *branch;
    }
    reject(ESTALE, "disk changed");
}

Handle Files::create(const Grant &actor, const std::string &name, Bytes unit, std::size_t width) {
    std::lock_guard guard(lock_);
    if (!actor.can_write || actor.owner.empty())
        reject(EACCES, "create");
    if (store_) store_->check();
    if (!metadata::valid_name(name) || !unit || !width || width > 99)
        reject(EINVAL, "name or layout");
    if (catalog_.count(name))
        reject(EEXIST, "logical name");

    File file{{name, 1}, unit, {}, 0};
    for (auto *branch : pool_) {
        auto status = branch->probe();
        if (status.health == Health::ready) {
            file.parts.push_back({status.disk, metadata::child_name(name, file.parts.size(), width)});
            if (file.parts.size() == width)
                break;
        }
    }
    if (file.parts.size() != width)
        reject(ENODEV, "insufficient writable branches");

    std::size_t created = 0;
    try {
        for (const Part &part : file.parts) {
            resolve(part).create(part);
            ++created;
        }
        catalog_.emplace(name, Entry{file, actor.owner, {}, std::nullopt});
        save();
    } catch (...) {
        // 目录换名后若无法确认同步结果，留下子文件，重开任务再检查。
        if (store_ && store_->uncertain()) throw;
        catalog_.erase(name);
        bool cleanup_failed = false;
        while (created > 0) {
            const Part &part = file.parts[--created];
            try {
                resolve(part).discard(part);
            } catch (const std::system_error &) {
                cleanup_failed = true;
            }
        }
        if (cleanup_failed)
            reject(EIO, "unpublished child requires reconciliation");
        throw;
    }
    return file.handle;
}

const Files::Entry &Files::lookup(const Grant &actor, const Handle &handle) const {
    if (store_) store_->check();
    auto pos = catalog_.find(handle.name);
    if (pos == catalog_.end())
        reject(ENOENT, "file");
    if (actor.owner != pos->second.owner)
        reject(EACCES, "owner");
    if (pos->second.file.handle.version != handle.version)
        reject(ESTALE, "layout");
    return pos->second;
}

Handle Files::open(const Grant &actor, const std::string &name) const {
    std::lock_guard guard(lock_);
    if (store_) store_->check();
    auto pos = catalog_.find(name);
    if (pos == catalog_.end()) reject(ENOENT, "file");
    return lookup(actor, pos->second.file.handle).file.handle;
}

File Files::stat(const Grant &actor, const Handle &handle) const {
    std::lock_guard guard(lock_);
    return lookup(actor, handle).file;
}

std::vector<Handle> Files::list(const Grant &actor) const {
    std::lock_guard guard(lock_);
    if (store_) store_->check();
    std::vector<Handle> result;
    for (const auto &[name, entry] : catalog_) {
        if (entry.owner == actor.owner)
            result.push_back(entry.file.handle);
    }
    return result;
}

Receipt Files::append(const Grant &actor, const Handle &handle, std::uint64_t request_id,
                      Bytes offset, std::string_view data) {
    std::lock_guard guard(lock_);
    if (!actor.can_write)
        reject(EACCES, "write");
    lookup(actor, handle);
    Entry &entry = catalog_.at(handle.name);
    File &file = entry.file;
    if (!request_id || data.empty())
        reject(EINVAL, "empty request");

    const auto digest = metadata::digest(data);
    auto previous = entry.requests.find(request_id);
    if (previous != entry.requests.end()) {
        const Request &request = previous->second;
        if (request.offset != offset || request.count != data.size() || request.digest != digest)
            reject(EINVAL, "request ID reused with different bytes");
        if (request.published)
            return {request_id, offset + data.size(), true};
    }

    if (entry.pending && *entry.pending != request_id)
        reject(EBUSY, "resolve pending write first");
    if (offset != file.committed)
        reject(EINVAL, "non-contiguous append");

    const auto pieces = split(offset, data.size(), file.unit, file.parts.size());
    if (previous == entry.requests.end()) {
        // 先记录本批的起点、长度和摘要。中断后只能拿同号、同内容重试。
        entry.requests.emplace(request_id, Request{offset, data.size(), digest, false, 0, {}, {}});
        entry.pending = request_id;
        try {
            save();
        } catch (...) {
            entry.requests.erase(request_id);
            entry.pending.reset();
            throw;
        }
    }

    auto &request = entry.requests.at(request_id);
    const char *stage = "write_at";
    const Part *current = nullptr;
    try {
        std::set<std::size_t> touched;
        for (const Slice &slice : pieces) {
            const Part &part = file.parts[slice.index];
            current = &part;
            resolve(part).write_at(part, slice.physical,
                                   data.substr(slice.logical - offset, slice.count));
            touched.insert(slice.index);
        }
        stage = "sync";
        for (auto index : touched) {
            const Part &part = file.parts[index];
            current = &part;
            resolve(part).sync(part);
        }
    } catch (const std::system_error &error) {
        request.last_error = error.code().value();
        request.failure_stage = stage;
        request.failed_media_id = current->disk.media_id;
        save();
        throw;
    }

    // 持锁发布。清单写入失败时，其他读者不能看到刚刚增加的字节。
    auto previous_record = request;
    file.committed += data.size();
    request.published = true;
    request.last_error = 0;
    request.failure_stage.clear();
    request.failed_media_id.clear();
    entry.pending.reset();
    try {
        save();
    } catch (...) {
        file.committed = offset;
        request = std::move(previous_record);
        entry.pending = request_id;
        throw;
    }
    return {request_id, file.committed, false};
}

std::string Files::read(const Grant &actor, const Handle &handle, Bytes offset, Bytes count) const {
    std::lock_guard guard(lock_);
    const File &file = lookup(actor, handle).file;
    if (offset >= file.committed)
        return {};
    count = std::min(count, file.committed - offset);
    std::string result;
    for (const auto &s : split(offset, count, file.unit, file.parts.size())) {
        const Part &part = file.parts[s.index];
        result += resolve(part).read_at(part, s.physical, s.count);
    }
    return result;
}

Files::WriteProgress Files::query_write(const Grant &actor, const Handle &handle,
                                        std::uint64_t target_request_id) const {
    std::lock_guard guard(lock_);
    const auto &entry = lookup(actor, handle);
    auto pos = entry.requests.find(target_request_id);
    if (pos == entry.requests.end())
        reject(ENOENT, "unknown write request");
    const auto &write = pos->second;
    return {target_request_id, write.offset, write.count,
            write.published, entry.file.committed, write.last_error,
            write.failure_stage, write.failed_media_id};
}

Files::WriteProgress Files::sync_to(const Grant &actor, const Handle &handle,
                                    std::uint64_t target_request_id) const {
    // append 在同一把锁内完成各分支同步和提交。取得锁后核实目标批次的结果。
    auto progress = query_write(actor, handle, target_request_id);
    if (!progress.committed)
        reject(progress.last_error ? progress.last_error : EAGAIN, "write still pending");
    return progress;
}
}  // namespace storage
