#pragma once

#include "master/aggregation/layout.hpp"
#include "master/control/files.hpp"
#include <cerrno>
#include <system_error>

namespace storage {
struct ExportPiece {
    Bytes start;
    Bytes count;
    std::string data;
    int error;
};

// 先记下本次检查的长度，检查过程中追加的数据留到下次处理。
// 保留每段的原始偏移和错误码，才能区分数据缺失和内容恰好全为零。
inline std::vector<ExportPiece> inspect_ranges(const Files &files, const Grant &actor,
                                               const Handle &handle) {
    const File file = files.stat(actor, handle);
    std::vector<ExportPiece> pieces;
    for (const auto &s : split(0, file.committed, file.unit, file.parts.size())) {
        try {
            auto data = files.read(actor, handle, s.logical, s.count);
            pieces.push_back({s.logical, s.count, std::move(data), 0});
        } catch (const std::system_error &e) {
            const int error = e.code().value();
            if (error != ENODEV && error != EIO && error != ESTALE)
                throw;
            pieces.push_back({s.logical, s.count, {}, error});
        }
    }
    return pieces;
}
}  // namespace storage
