#pragma once
#include "interfaces/storage.hpp"

namespace storage {
// 按条带单元边界拆分 [offset, offset+count)。盘数为 1 时所有数据落在同一文件。
std::vector<Slice> split(Bytes offset, Bytes count, Bytes unit, std::size_t width);
}  // namespace storage
