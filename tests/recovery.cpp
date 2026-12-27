// 四个目录共用同一台机器的文件系统。每个案例都有独立的目录，信号只发给写入子进程自身。
#include "ext4-reliability/posix_branch.hpp"
#include "master/control/files.hpp"
#include "node-sdk/recorder.hpp"
#include "client/reader.hpp"
#include "ground-tools/export.hpp"
#include <cerrno>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace storage;
using metadata::Start;
namespace fs = std::filesystem;
namespace {
const Grant writer{"lab", true}, reader{"lab", false};
const std::string first = "ABCDEFGHIJKLMNOPQRST", tail = "uvwxyz", full = first + tail;
void require_result(bool ok) {
    if (!ok) throw std::runtime_error("unexpected recovery result");
}
template<class F> void expect(int code, F run) {
    try { run(); }
    catch (const std::system_error &e) {
        if (e.code().value() != code) throw;
        return;
    }
    throw std::runtime_error("expected error was missing");
}
struct Task {
    fs::path root;
    Task() {
        fs::create_directories("build");
        char pattern[] = "build/recovery-XXXXXX";
        if (!::mkdtemp(pattern)) throw std::system_error(errno, std::generic_category());
        root = pattern;
        for (auto s : {"A","B","C","D","meta"}) fs::create_directory(root / s);
    }
    ~Task() { std::error_code ec; fs::remove_all(root, ec); }
    std::string meta() const { return (root / "meta").string(); }
    fs::path manifest() const { return root / "meta/manifest.v1"; }
};
enum class Stop { normal, sync_error, write_error, partial, syncing, published, snapshot_error };
struct BBranch : PosixBranch {
    using PosixBranch::PosixBranch;
    Stop point = Stop::normal;
    void write_at(const Part &p, Bytes offset, std::string_view data) override {
        if (point == Stop::write_error) throw std::system_error(ENOSPC,std::generic_category());
        PosixBranch::write_at(p, offset, data);
        if (point == Stop::partial) ::raise(SIGKILL); // B 已写，C 还没写
    }
    void sync(const Part &p) override {
        if (point == Stop::sync_error) throw std::system_error(EIO, std::generic_category());
        if (point == Stop::syncing) ::raise(SIGKILL);
        PosixBranch::sync(p);
        if (point == Stop::snapshot_error) {
            // 仅对当前子进程限制新写入，让清单临时文件写入失败。
            struct rlimit limit{};
            require_result(::getrlimit(RLIMIT_FSIZE, &limit) == 0);
            limit.rlim_cur = 0;
            ::signal(SIGXFSZ, SIG_IGN);
            require_result(::setrlimit(RLIMIT_FSIZE, &limit) == 0);
        }
    }
};
struct Pool {
    PosixBranch a;
    BBranch b;
    PosixBranch c, d;
    explicit Pool(const Task &t)
        : a("A", t.root/"A"), b("B", t.root/"B"), c("C", t.root/"C"), d("D", t.root/"D") {}
    std::vector<Branch *> ordered() { return {&a,&b,&c,&d}; }
    std::vector<Branch *> shuffled() { return {&d,&b,&a,&c}; }
};

void produce(const Task &task, Stop point) {
    auto pid = ::fork();
    require_result(pid >= 0);
    if (!pid) {
        try {
            Pool p(task);
            Files f(p.ordered(), task.meta(), Start::create);
            const auto h = f.create(writer, "stream", 4, 4);
            Recorder sdk(f, writer, h);
            sdk.stage(41, first);
            require_result(sdk.flush().prefix == 20);
            p.b.point = point;
            sdk.stage(42, tail);
            if (point == Stop::sync_error || point == Stop::write_error || point == Stop::snapshot_error) {
                expect(point == Stop::sync_error ? EIO : point == Stop::write_error ? ENOSPC : EFBIG, [&]{ sdk.flush(); });
                require_result(sdk.occupied() && f.read(reader,h,0,99) == first);
            } else {
                require_result(sdk.flush().prefix == 26);
                if (point == Stop::published) ::raise(SIGKILL);
            }
            ::_exit(0);
        } catch (const std::exception &e) {
            std::cerr << e.what() << std::endl;
            ::_exit(2);
        }
    }
    int status = 0;
    require_result(::waitpid(pid,&status,0) == pid);
    if (point == Stop::partial || point == Stop::syncing || point == Stop::published)
        require_result(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    else
        require_result(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
std::string raw(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    require_result(in.good());
    return {std::istreambuf_iterator<char>(in), {}};
}

void committed() {
    Task t;
    produce(t,Stop::normal);
    Pool p(t);
    Files f(p.shuffled(),t.meta(),Start::reopen);
    auto h = f.open(reader,"stream");
    require_result(f.list(reader).size()==1 && f.list({"other",false}).empty());
    expect(EACCES,[&]{ f.open({"other",true},"stream"); });
    expect(ESTALE,[&]{ f.stat(reader,{"stream",2}); });
    const auto file = f.stat(reader,h);
    require_result(file.committed==26 && file.unit==4 && file.parts.size()==4);
    std::string order;
    for (const auto &part : file.parts) order += part.disk.media_id;
    const auto data = f.read(reader,h,0,80);
    auto clip = fetch_unique(FileService(f,reader),"str",3,7);
    auto end = f.read(reader,h,24,8);
    require_result(order=="ABCD" && data==full && clip=="DEFGHIJ" && end=="yz");
    require_result(inspect_ranges(f,reader,h).size()==7 && f.sync_to(reader,h,41).confirmed_bytes==26);
    std::cout << "M01 PASS entries=" << f.list(reader).size() << " pool=DBAC layout=" << order
              << " confirmed=" << file.committed << " read=" << data << " clip=" << clip
              << " eof=" << end << " owner=EACCES version=ESTALE\n";
}
void pending(Stop point, const char *label) {
    Task t;
    produce(t,point);
    Pool p(t);
    const auto b = raw(t.root/"B/stream.p02of04");
    const auto c = raw(t.root/"C/stream.p03of04");
    require_result(b=="EFGHuvwx" && c==(point==Stop::partial ? "IJKL" : "IJKLyz"));
    {
        Files f(p.shuffled(),t.meta(),Start::reopen);
        const auto h = f.open(reader,"stream");
        auto q = f.query_write(reader,h,42);
        require_result(!q.committed && q.confirmed_bytes==20 && q.file_offset_bytes==20 && q.byte_count==6);
        require_result(q.last_error == (point==Stop::sync_error ? EIO : 0));
        if (q.last_error) require_result(q.failure_stage=="sync" && q.failed_media_id=="B");
        expect(q.last_error ? EIO : EAGAIN,[&]{ f.sync_to(reader,h,42); });
        auto visible = f.read(reader,h,20,6);
        require_result(visible.empty());
        expect(EBUSY,[&]{ f.append(writer,h,43,20,tail); });
        expect(EINVAL,[&]{ f.append(writer,h,42,20,"uvwxyz!"); });
        expect(EINVAL,[&]{ f.append(writer,h,42,20,"uvwxy!"); });
        expect(EINVAL,[&]{ f.append(writer,h,42,21,tail); });
        auto r = f.append(writer,h,42,20,tail);
        require_result(!r.repeated && r.prefix==26 && f.sync_to(reader,h,42).last_error==0);
        std::cout << label << " B=" << b << " C=" << c << " confirmed=" << q.confirmed_bytes
                  << " error=" << q.last_error << " visible_tail=" << visible.size()
                  << " retry=" << r.prefix;
    }
    Files again(p.ordered(),t.meta(),Start::reopen);
    auto h = again.open(reader,"stream");
    require_result(again.read(reader,h,0,80)==full && again.query_write(reader,h,42).committed);
    std::cout << " reopened=" << again.stat(reader,h).committed << '\n';
}
void dedup() {
    Task t;
    produce(t,Stop::published);
    Pool p(t);
    Files f(p.ordered(),t.meta(),Start::reopen);
    auto h = f.open(reader,"stream");
    auto result = f.append(writer,h,42,20,tail);
    require_result(result.prefix==26 && result.repeated && f.read(reader,h,0,80)==full);
    require_result(f.append(writer,h,41,0,first).prefix==20 && f.query_write(reader,h,41).confirmed_bytes==26);
    expect(ENOENT,[&]{ f.query_write(reader,h,77); });
    std::cout << "M06 PASS SIGKILL_after_commit repeated=" << result.repeated
              << " prefix=" << result.prefix << " old_receipt=20 query=26\n";
}
void manifest_errors() {
    Task t;
    Pool p(t);
    expect(ENOENT,[&]{ Files f(p.ordered(),t.meta(),Start::reopen); });
    {
        Files f(p.ordered(),t.meta(),Start::create);
        expect(EWOULDBLOCK,[&]{ Files other(p.ordered(),t.meta(),Start::reopen); });
        f.create(writer,"empty",4,4);
    }
    expect(EEXIST,[&]{ Files f(p.ordered(),t.meta(),Start::create); });
    std::ofstream(t.root/"meta/.manifest-stale") << "partial";
    {
        Files f(p.ordered(),t.meta(),Start::reopen);
        require_result(f.stat(reader,f.open(reader,"empty")).committed==0);
    }
    fs::resize_file(t.manifest(), 32);
    expect(EBADMSG,[&]{ Files f(p.ordered(),t.meta(),Start::reopen); });
    std::cout << "M07 PASS missing=ENOENT locked=EWOULDBLOCK reset=EEXIST stale_tmp=ignored truncated=EBADMSG\n";
}
void damage() {
    Task t;
    produce(t, Stop::normal);
    Pool p(t);
    auto load = [&]{ Files f(p.ordered(),t.meta(),Start::reopen); };
    auto text = raw(t.manifest());
    auto bad = text;
    auto pos = bad.find(" 26 4 2");
    require_result(pos!=std::string::npos);
    bad[pos+2]='5';
    std::ofstream(t.manifest()) << bad;
    expect(EBADMSG,load);
    // 重新计算校验值后，错误的长度仍要被范围校验拒绝。
    auto body = bad.substr(65);
    std::ofstream(t.manifest()) << metadata::digest(body) << '\n' << body;
    expect(EBADMSG,load);
    std::ofstream(t.manifest()) << text;
    load();
    auto leaf = t.root/"A/stream.p01of04";
    std::ofstream(leaf) << "XBCDQRST";
    expect(EBADMSG,load);
    fs::resize_file(leaf,1);
    expect(EIO,load);
    fs::remove(leaf);
    expect(ENOENT,load);
    std::cout << "M08 PASS checksum=EBADMSG inconsistent_length=EBADMSG data=EBADMSG short=EIO absent=ENOENT\n";
}
void media() {
    Task t;
    produce(t,Stop::normal);
    Pool p(t);
    auto load = [&]{ Files f(p.ordered(),t.meta(),Start::reopen); };
    p.b.set_health(Health::offline);
    expect(ENODEV,load);
    p.b.set_health(Health::ready);
    p.b.replace_media();
    expect(ESTALE,load);
    fs::rename(t.root/"B",t.root/"oldB");
    fs::create_directory(t.root/"B");
    Pool q(t);
    expect(ESTALE,[&]{ Files f(q.ordered(),t.meta(),Start::reopen); });
    std::cout << "M09 PASS offline=ENODEV generation=ESTALE replacement=ESTALE\n";
}
void more_files() {
    Task t;
    Pool p(t);
    const std::string name = "图 像 \"a\".bin", data(70000,'\0');
    {
        Files f(p.ordered(),t.meta(),Start::create);
        auto h = f.create(writer,name,4096,1);
        f.append(writer,h,71,0,data);
        f.append(writer,h,11,data.size(),"Z");
        auto second = f.create(writer,"clip",4,2);
        f.append(writer,second,71,0,tail);
    }
    Files f(p.shuffled(),t.meta(),Start::reopen);
    auto h = f.open(reader,name);
    require_result(f.list(reader).size()==2 && f.read(reader,h,0,80000)==data+"Z");
    require_result(f.read(reader,f.open(reader,"clip"),0,20)==tail);
    std::cout << "M10 PASS entries=2 binary=" << f.stat(reader,h).committed
              << " request_order=71,11 clip=uvwxyz\n";
}
void write_error() {
    Task t;
    produce(t, Stop::write_error);
    Pool p(t);
    Files f(p.ordered(),t.meta(),Start::reopen);
    auto h = f.open(reader,"stream");
    auto q = f.query_write(reader,h,42);
    require_result(q.last_error==ENOSPC && q.failure_stage=="write_at" && q.failed_media_id=="B");
    require_result(!q.committed && q.confirmed_bytes==20 && f.read(reader,h,0,80)==first);
    expect(ENOSPC,[&]{ f.sync_to(reader,h,42); });
    auto r = f.append(writer,h,42,20,tail);
    auto next = f.sync_to(reader,h,42);
    require_result(r.prefix==26 && next.failed_media_id.empty() && next.failure_stage.empty());
    std::cout << "M11 PASS failed=" << q.failed_media_id << "." << q.failure_stage
              << " ENOSPC confirmed=" << q.confirmed_bytes << " retry=" << r.prefix << '\n';
}
}  // namespace
int main() {
    try {
        committed();
        pending(Stop::sync_error, "M02 PASS B.sync=EIO");
        pending(Stop::partial, "M03 PASS SIGKILL_after_B");
        pending(Stop::syncing, "M04 PASS SIGKILL_at_sync");
        pending(Stop::snapshot_error, "M05 PASS snapshot=EFBIG");
        dedup();
        manifest_errors();
        damage();
        media();
        more_files();
        write_error();
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
