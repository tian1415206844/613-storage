#pragma once

#include "interfaces/storage.hpp"

// 这些结构供进程内调用，跨节点传输时要逐字段编码。
// 字段顺序、字节序和设备完成条件由接口双方约定。
namespace storage {
struct Transfer {
    std::uint64_t session_id;
    std::uint64_t request_id;
    Handle file;
    Part part;
    Slice slice;
    std::uint64_t buffer_id;  // 仅在当前会话有效的缓冲区编号
    Bytes buffer_offset;
    bool write;
};
struct Completion {
    std::uint64_t request_id;
    std::uint64_t generation;
    Bytes transferred;
    bool device_stopped;
    bool visible;
    int error;
};

struct RecoveryReport {
    Identity disk;
    bool readable;
    bool writable;
    std::vector<std::string> damaged_objects;
    std::string evidence_id;
};

class Recovery {
public:
    virtual ~Recovery() = default;
    // E05。离线检查前，先隔离磁盘并确认已经停止访问。
    virtual RecoveryReport inspect(const Identity &disk) = 0;
};

class MediaService {
public:
    virtual ~MediaService() = default;
    virtual std::string submit(const Handle &file, std::string_view operation,
                               std::string_view output_ref) = 0;
    virtual std::string result(std::string_view job_id) = 0;
};
}  // namespace storage
