// 每条命令只运行一个阶段。下一次启动仅凭任务目录找回文件和请求状态。
#include "master/control/files.hpp"
#include "ext4-reliability/posix_branch.hpp"
#include <filesystem>
#include <iostream>
#include <system_error>
#include <cerrno>

using namespace storage;
namespace fs = std::filesystem;
struct ExampleB : PosixBranch {
    using PosixBranch::PosixBranch;
    bool fail_sync = false;
    void sync(const Part &p) override {
        if (fail_sync) throw std::system_error(EIO, std::generic_category(), "example B");
        PosixBranch::sync(p);
    }
};

int main(int argc, char **argv) try {
    if (argc != 3) throw std::invalid_argument("restart new|fail|show|retry DIRECTORY");
    const std::string action = argv[1];
    const fs::path root = argv[2];
    if (action == "new") {
        // 只在新目录创建示例，保留所有结果，方便逐步检查文件。
        if (!fs::create_directory(root)) throw std::invalid_argument("choose an unused directory");
        for (auto name : {"A","B","C","D","meta"}) fs::create_directory(root/name);
    } else if (action != "fail" && action != "show" && action != "retry") {
        throw std::invalid_argument("unknown action");
    }
    PosixBranch a("A",root/"A"), c("C",root/"C"), d("D",root/"D");
    ExampleB b("B",root/"B");
    const Grant actor{"lab",true};
    Files f({&a,&b,&c,&d}, root/"meta", action=="new" ? metadata::Start::create
                                                     : metadata::Start::reopen);
    if (action=="new") {
        auto h = f.create(actor,"stream",4,4);
        f.append(actor,h,41,0,"ABCDEFGHIJKLMNOPQRST");
    }
    const auto h = f.open(actor,"stream");
    if (action=="fail") {
        if (f.stat(actor,h).committed!=20) throw std::logic_error("expected prefix 20");
        b.fail_sync=true;
        try {
            f.append(actor,h,42,20,"uvwxyz");
            throw std::logic_error("expected sync error");
        } catch (const std::system_error &e) {
            if (e.code().value()!=EIO || f.query_write(actor,h,42).last_error!=EIO) throw;
            std::cout << "B.sync=EIO ";
        }
    } else if (action=="retry") {
        // 原数据由调用方重新提供。清单只保存摘要，不能从摘要反推出这六个字节。
        f.query_write(actor,h,42);
        auto r = f.append(actor,h,42,20,"uvwxyz");
        std::cout << "repeated=" << r.repeated << " ";
        f.sync_to(actor,h,42);
    }
    std::cout << action << " name=" << h.name << " confirmed=" << f.stat(actor,h).committed
              << " data=" << f.read(actor,h,0,80);
    try {
        auto q = f.query_write(actor,h,42);
        std::cout << " request42=" << (q.committed?"confirmed":"pending")
                  << " error=" << q.last_error;
        if (q.last_error) std::cout << " failed=" << q.failed_media_id << "." << q.failure_stage;
    } catch (const std::system_error &e) {
        if (e.code().value()!=ENOENT) throw;
    }
    std::cout << '\n';
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
