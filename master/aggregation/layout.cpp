#include "master/aggregation/layout.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace storage {
std::vector<Slice> split(Bytes offset, Bytes count, Bytes unit, std::size_t width) {
    if (!unit || !width)
        throw std::invalid_argument("empty layout");
    if (count > std::numeric_limits<Bytes>::max() - offset)
        throw std::overflow_error("range overflows");

    std::vector<Slice> slices;
    while (count > 0) {
        // 先截到当前组的末尾，再用组号的余数选分支、商算该分支已写过几组。
        const Bytes stripe = offset / unit;
        const Bytes inside = offset % unit;
        const Bytes length = std::min(count, unit - inside);
        const auto index = static_cast<std::size_t>(stripe % width);
        const Bytes local = (stripe / width) * unit + inside;
        slices.push_back({index, local, offset, length});
        offset += length;
        count -= length;
    }
    return slices;
}
}  // namespace storage
