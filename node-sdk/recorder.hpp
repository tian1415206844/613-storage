#pragma once

#include "master/control/files.hpp"
#include <stdexcept>

namespace storage {
// 原型用进程内的字节串模拟从节点准备好的数据。
// 一个记录器按顺序向一个文件追加内容。
class Recorder {
public:
    Recorder(Files &files, Grant actor, Handle file)
        : files_(files), actor_(std::move(actor)), file_(std::move(file)),
          offset_(files_.stat(actor_, file_).committed) {}

    void stage(std::uint64_t request_id, std::string data) {
        if (pending_)
            throw std::logic_error("buffer in use");
        if (!request_id || data.empty())
            throw std::invalid_argument("empty submission");
        id_ = request_id;
        pending_ = std::move(data);
    }

    Receipt flush() {
        if (!pending_)
            throw std::logic_error("empty buffer");
        // 追加失败会直接抛出异常，原请求号和内容仍保留在缓冲区。
        const auto ack = files_.append(actor_, file_, id_, offset_, *pending_);
        offset_ = ack.prefix;
        pending_.reset();
        return ack;
    }

    bool occupied() const { return pending_.has_value(); }
private:
    Files &files_;
    Grant actor_;
    Handle file_;
    Bytes offset_;
    std::uint64_t id_ = 0;
    std::optional<std::string> pending_;
};
}  // namespace storage
