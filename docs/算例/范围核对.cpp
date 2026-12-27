// 从开发工作区编译，命令见同目录的说明。使用临时目录，不访问实验盘。
#include "ext4-reliability/posix_branch.hpp"
#include "master/control/files.hpp"
#include "master/aggregation/layout.hpp"
#include "ground-tools/export.hpp"

#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace storage;
static void check(bool ok) {
    if (!ok) throw std::logic_error("calculation mismatch");
}

int main() {
    PosixBranch a("A"), b("B"), c("C"), d("D");
    Files files({&a, &b, &c, &d});
    const Grant user{"sample", true};
    const auto h = files.create(user, "stream", 4, 4);
    const std::string data = "ABCDEFGHIJKLMNOPQRST";
    check(files.append(user, h, 41, 0, data).prefix == 20);
    const auto layout = files.stat(user, h);
    const std::vector<std::pair<Bytes, Bytes>> examples{
        {3,7}, {17,1}, {4,4}, {18,7}, {20,1}, {7,0}, {3,1}, {0,20}, {14,5}
    };
    for (const auto &[offset, count] : examples) {
        // 先由文件接口裁到有效末尾，再列出实际读取范围经过的每一段。
        const auto r = files.read(user, h, offset, count);
        check(r == data.substr(offset, count));
        std::cout << "offset " << offset << " count " << count
                  << " => " << r << " (" << r.size() << ")\n";
        for (const auto &s : split(offset, r.size(), layout.unit, layout.parts.size())) {
            const auto &part = layout.parts.at(s.index);
            std::cout << "  " << s.logical << " -> " << part.disk.media_id
                      << " local " << s.physical << " length " << s.count << '\n';
            // 用分支号、分支内偏移反推原位置。此处的数字仅用于本算例。
            const auto round = s.physical / layout.unit;
            check((round * layout.parts.size() + s.index) * layout.unit
                  + s.physical % layout.unit == s.logical);
        }
    }
    check(files.append(user, h, 42, 20, "uvwxyz").prefix == 26);
    const auto old = files.append(user, h, 41, 0, data);
    const auto now = files.stat(user, h).committed;
    std::cout << "replay=" << old.repeated << " receipt=" << old.prefix
              << " current=" << now << '\n';
    check(old.repeated && old.prefix == 20 && now == 26);
    b.set_health(Health::offline);
    Bytes readable = 0, missing = 0;
    for (const auto &p : inspect_ranges(files, user, h)) {
        std::cout << "range " << p.start << " count " << p.count
                  << " data " << p.data << " errno " << p.error << '\n';
        if (p.error) {
            check(p.error == ENODEV && (p.start == 4 || p.start == 20) && p.count == 4);
            missing += p.count;
        } else {
            check(p.data == (data + "uvwxyz").substr(p.start, p.count));
            readable += p.count;
        }
    }
    check(readable == 18 && missing == 8);
    std::cout << "readable=" << readable << " missing=" << missing << '\n';
}
