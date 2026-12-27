#pragma once
#include "server/file_service.hpp"
#include <stdexcept>

namespace storage {
// 示例只自动打开唯一匹配的结果。有多个结果时由调用方选择。
inline std::string fetch_unique(const FileService &service, std::string_view query,
                                Bytes offset, Bytes count) {
    auto matches = service.search(query);
    if (matches.size() != 1)
        throw std::invalid_argument("select exactly one result");
    return service.fetch(matches.front(), offset, count);
}
}  // namespace storage
