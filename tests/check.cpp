#include "client/reader.hpp"
#include "ext4-reliability/posix_branch.hpp"
#include "ground-tools/export.hpp"
#include "node-sdk/recorder.hpp"
#include <atomic>
#include <iostream>
#include <limits>
#include <thread>

using namespace storage;

static void check(bool valid) {
    if (!valid)
        throw std::runtime_error("unexpected result");
}
template<class Error, class Action>
void expect(Action action) {
    try { action(); }
    catch (const Error &) { return; }
    throw std::runtime_error("error expected");
}
template<class Action>
void expect_errno(int expected, Action action) {
    try { action(); }
    catch (const std::system_error &e) {
        check(e.code().value() == expected);
        return;
    }
    throw std::runtime_error("errno expected");
}

struct FaultBranch : PosixBranch {
    using PosixBranch::PosixBranch;
    bool fail_sync = false;
    bool fail_create = false;
    void sync(const Part &part) override {
        if (fail_sync)
            throw std::system_error(EIO, std::generic_category());
        PosixBranch::sync(part);
    }
    void create(const Part &part) override {
        if (fail_create)
            throw std::system_error(ENOSPC, std::generic_category());
        PosixBranch::create(part);
    }
};

int main() {
    PosixBranch a("A"), c("C"), d("D");
    FaultBranch b("B");
    Files files({&a, &b, &c, &d});
    const Grant writer{"lab", true}, reader{"lab", false}, other{"other", true};
    expect<std::invalid_argument>([] { split(0, 1, 0, 1); });
    expect<std::invalid_argument>([] { split(0, 1, 1, 0); });
    expect<std::overflow_error>([] { split(std::numeric_limits<Bytes>::max(), 1, 4, 2); });
    for (unsigned width = 1; width <= 4; ++width) {
        for (Bytes unit : {1, 3, 4, 16}) {
            for (Bytes start = 0; start < 64; ++start) {
                Bytes cursor = start;
                for (auto s : split(start, 37, unit, width)) {
                    check(s.logical == cursor && s.count > 0 && s.index < width);
                    check(s.count <= unit - s.physical % unit);
                    check((s.physical / unit * width + s.index) * unit +
                          s.physical % unit == cursor);
                    cursor += s.count;
                }
                check(cursor == start + 37);
            }
        }
    }
    std::cout << "T01 PASS 1024 layout round trips, invalid parameters and overflow\n";

    expect_errno(EINVAL, [&] { files.create(writer, "../x", 4, 1); });
    expect_errno(EINVAL, [&] { Files bad({&a, &a}); });
    expect_errno(ENODEV, [&] { files.create(writer, "x", 4, 5); });
    b.fail_create = true;
    expect_errno(ENOSPC, [&] { files.create(writer, "stream", 4, 4); });
    check(files.list(reader).empty());
    b.fail_create = false;
    auto h = files.create(writer, "stream", 4, 4);
    expect_errno(EEXIST, [&] { files.create(writer, "stream", 4, 4); });
    std::cout << "T02 PASS admission, partial create cleanup and retry\n";

    std::string data = "ABCDEFGHIJKLMNOPQRST";
    const auto ack = files.append(writer, h, 41, 0, data);
    check(ack.prefix == 20 && !ack.repeated);
    auto info = files.stat(reader, h);
    check(a.read_at(info.parts[0], 0, 8) == "ABCDQRST");
    check(b.read_at(info.parts[1], 0, 4) == "EFGH");
    check(c.read_at(info.parts[2], 0, 4) == "IJKL");
    check(d.read_at(info.parts[3], 0, 4) == "MNOP");
    check(files.read(reader, h, 0, 100) == data && files.read(reader, h, 20, 1).empty());
    check(files.list(reader).size() == 1);
    std::cout << "T03 PASS child bytes, unified listing, EOF and tail\n";

    FileService service(files, reader);
    check(fetch_unique(service, "tre", 3, 7) == "DEFGHIJ");
    check(files.list(other).empty());
    expect_errno(EACCES, [&] { files.read(other, h, 0, 1); });
    expect_errno(EACCES, [&] { files.append(reader, h, 42, 20, "x"); });
    expect_errno(ESTALE, [&] { service.fetch({h.name, 2}, 0, 2); });
    std::cout << "T04 PASS lookup, cross-unit read, access denial and stale version\n";

    check(files.append(writer, h, 41, 0, data).repeated);
    expect_errno(EINVAL, [&] { files.append(writer, h, 41, 0, "changed"); });
    expect_errno(EINVAL, [&] { files.append(writer, h, 42, 25, "hole"); });
    std::cout << "T05 PASS replay, ID conflict and offset guard\n";

    Recorder node(files, writer, h);
    node.stage(42, "uvwxyz");
    b.fail_sync = true;
    expect_errno(EIO, [&] { node.flush(); });
    check(node.occupied() && files.stat(reader, h).committed == 20);
    check(files.read(reader, h, 20, 6).empty());
    expect_errno(EBUSY, [&] { files.append(writer, h, 43, 20, "y"); });
    b.fail_sync = false;
    check(node.flush().prefix == 26 && !node.occupied());
    check(files.read(reader, h, 0, 90) == data + "uvwxyz");
    std::cout << "T06 PASS injected sync failure, prefix 20 -> 20 -> 26, buffer retained\n";

    b.set_health(Health::offline);
    expect_errno(ENODEV, [&] { service.fetch(h, 3, 7); });
    check(service.fetch(h, 8, 4) == "IJKL");
    auto pieces = inspect_ranges(files, reader, h);
    check(pieces.size() == 7 && pieces[1].error == ENODEV && pieces[5].error == ENODEV);
    check(pieces[1].start == 4 && pieces[5].start == 20 && pieces[6].data == "yz");
    a.set_health(Health::read_only);
    auto next = files.create(writer, "photo", 4, 1);
    check(files.stat(reader, next).parts.front().disk.media_id == "C");
    files.append(writer, next, 44, 0, "IMG");
    check(service.fetch(next, 0, 10) == "IMG");
    b.replace_media();
    b.set_health(Health::ready);
    expect_errno(ESTALE, [&] { files.read(reader, h, 4, 1); });
    std::cout << "T07 PASS missing ranges, read-only exclusion, healthy create and disk generation\n";

    std::atomic<unsigned> new_writes{0};
    auto same_request = [&] {
        if (!files.append(writer, next, 45, 3, "X").repeated)
            ++new_writes;
    };
    std::thread first(same_request), second(same_request);
    first.join();
    second.join();
    check(new_writes == 1 && files.read(reader, next, 0, 10) == "IMGX");
    std::cout << "T08 PASS two simultaneous submissions, one append\n";
}
