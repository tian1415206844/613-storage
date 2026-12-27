#pragma once

#include "interfaces/extensions.hpp"

namespace storage {
// P01 至 P02 只传递控制信息，文件内容经板卡驱动提供的数据通路传输。
// 请求超时时先查询设备实际状态，再处理占用的缓冲区。
class Transport {
public:
    virtual ~Transport() = default;
    virtual void submit(const Transfer &request) = 0;
    virtual Completion query(std::uint64_t session, std::uint64_t request) = 0;
    virtual void stop(std::uint64_t session, std::uint64_t request) = 0;
};
}  // namespace storage
