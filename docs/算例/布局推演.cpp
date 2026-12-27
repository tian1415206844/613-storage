// 只用现有 split 函数做设计验算，不打开或改变任何磁盘文件。
#include "master/aggregation/layout.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace storage;
static void check(bool ok) {
    if (!ok) throw std::logic_error("unexpected layout");
}

int main() {
    // 长度为 n 的连续前缀，在第 i 块盘上占多少字节？
    unsigned tested = 0;
    for (unsigned w : {1U, 2U, 3U, 4U}) {
        for (Bytes u : {1, 3, 4, 16}) {
            for (Bytes n = 0; n <= 128; ++n) {
                std::vector<Bytes> totals(w, 0);
                for (const auto &s : split(0, n, u, w))
                    totals.at(s.index) += s.count;
                const Bytes round = n / (u * w), tail = n % (u * w);
                for (unsigned i = 0; i < w; ++i) {
                    const Bytes extra = tail > u * i ? std::min(u, tail - u * i) : 0;
                    check(totals.at(i) == round * u + extra);
                }
                if (u == 4 && w == 4 && (n == 10 || n == 18 || n == 20 || n == 26)) {
                    std::cout << "prefix=" << n << " amounts";
                    for (const auto value : totals) std::cout << " " << value;
                    std::cout << '\n';
                }
                ++tested;
            }
        }
    }
    std::cout << "prefix cases=" << tested << '\n';

    // 四个分支的数字是各自从头已经连续同步的量。只计完整条带单元。
    auto contiguous = [](const std::vector<Bytes> &confirmed) {
        Bytes total = 0;
        for (const auto &s : split(0, 20, 4, 4)) {
            if (s.physical + s.count > confirmed.at(s.index)) break;
            total += s.count;
        }
        return total;
    };
    check(contiguous({8, 0, 4, 4}) == 4);
    check(contiguous({8, 4, 4, 4}) == 20);
    std::cout << "contiguous 4 -> 20\n";

    // F=4 的换盘示例。段表由本程序给定，盘内容为示例字符串。
    struct Segment {
        Bytes start, end;
        std::string order;
        std::vector<Bytes> base;
    };
    const std::vector<Segment> segments{{0,4,"ABCD",{0,0,0,0}}, {4,20,"ACD",{4,0,0}}};
    const std::vector<std::string> parts{"ABCDEFGHQRST", "", "IJKL", "MNOP"};
    const std::string original = "ABCDEFGHIJKLMNOPQRST";
    auto reassemble = [&](Bytes start, Bytes stop) {
        std::string bytes;
        for (const auto &seg : segments) {
            const Bytes first = std::max(start, seg.start), last = std::min(stop, seg.end);
            if (first >= last) continue;
            for (const auto &s : split(first-seg.start, last-first, 4, seg.order.size())) {
                const char disk = seg.order.at(s.index);
                const Bytes local = seg.base.at(s.index) + s.physical;
                if (start == 17 && stop == 18) check(disk == 'A' && local == 9);
                bytes += parts.at(disk - 'A').substr(local, s.count);
            }
        }
        return bytes;
    };
    unsigned ranges = 0;
    for (Bytes i = 0; i < 20; ++i) {
        for (Bytes j = i+1; j <= 20; ++j) {
            check(reassemble(i,j) == original.substr(i,j-i));
            ++ranges;
        }
    }
    std::cout << "two-segment ranges=" << ranges << " [3,10)=" << reassemble(3,10)
              << " [17,18)=" << reassemble(17,18) << '\n';
}
