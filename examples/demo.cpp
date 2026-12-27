#include "client/reader.hpp"
#include "ext4-reliability/posix_branch.hpp"
#include "ground-tools/export.hpp"
#include "node-sdk/recorder.hpp"
#include "platform/transport.hpp"
#include <iostream>

int main(int argc, char **argv) {
    using namespace storage;
    const std::string_view count = argc == 2 ? argv[1] : "4";
    if (argc > 2 || (count != "2" && count != "4")) {
        std::cerr << "用法：./build/demo [2|4]\n";
        return 2;
    }
    const std::size_t width = count == "2" ? 2 : 4;
    PosixBranch a("A"), b("B"), c("C"), d("D");
    Files files({&a, &b, &c, &d});
    const Grant writer{"demo", true}, reader{"demo", false};

    // 每组只用 4 个字节，便于对照输出手算每段的位置。
    const auto file = files.create(writer, "stream", 4, width);
    Recorder node(files, writer, file);
    node.stage(41, "ABCDEFGHIJKLMNOPQRST");
    const auto receipt = node.flush();
    std::cout << "request=" << receipt.request_id << " prefix=" << receipt.prefix << '\n';

    const auto info = files.stat(reader, file);
    for (const auto &piece : split(0, info.committed, info.unit, info.parts.size())) {
        const auto &part = info.parts[piece.index];
        std::cout << "L=" << piece.logical << " -> " << part.disk.media_id << '/'
                  << part.leaf << " +" << piece.physical << "  "
                  << files.read(reader, file, piece.logical, piece.count) << '\n';
    }

    FileService service(files, reader);
    std::cout << "query stream [3,10) = " << fetch_unique(service, "stream", 3, 7) << '\n';
    b.set_health(Health::offline);
    for (const auto &piece : inspect_ranges(files, reader, file)) {
        if (piece.error)
            std::cout << "B offline: missing [" << piece.start << ","
                      << piece.start + piece.count << ") errno=" << piece.error << '\n';
    }
    const auto image = files.create(writer, "image", 4, 1);
    files.append(writer, image, 42, 0, "IMG");
    std::cout << "new file " << image.name << " on "
              << files.stat(reader, image).parts.front().disk.media_id << " = "
              << fetch_unique(service, "image", 0, 3) << '\n';
}
