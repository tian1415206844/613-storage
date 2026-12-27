#pragma once

#include "master/control/files.hpp"

namespace storage {
// 原型直接传入已核验的调用身份。正式接入时，由服务端从会话取得身份。
class FileService {
public:
    FileService(const Files &files, Grant caller)
        : files_(files), caller_(std::move(caller)) {}

    std::vector<Handle> search(std::string_view fragment) const {
        std::vector<Handle> hits;
        for (const auto &file : files_.list(caller_)) {
            if (file.name.find(fragment) != std::string::npos)
                hits.push_back(file);
        }
        return hits;
    }

    std::string fetch(const Handle &file, Bytes offset, Bytes count) const {
        // 搜索结果只用来定位文件，实际读取还要检查访问权限和布局版本。
        return files_.read(caller_, file, offset, count);
    }
private:
    const Files &files_;
    Grant caller_;
};
}  // namespace storage
