// 运行一次完整业务。向 demo.py 逐行报告调用结果，仅输出本例内置的 ASCII 数据。
#include "client/reader.hpp"
#include "ext4-reliability/posix_branch.hpp"
#include "ground-tools/export.hpp"
#include "node-sdk/recorder.hpp"
#include <iostream>
#include <algorithm>
#include <charconv>
#include <cerrno>
#include <system_error>

using namespace storage;
namespace {
template<class... Args> void event(const char *type, const Args &...fields) {
    std::cout << type;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}
void require(bool ok) {
    if (!ok) throw std::logic_error("inconsistent workflow result");
}
template<class F> void must_fail(int code, F run) {
    try { run(); }
    catch (const std::system_error &e) {
        if (e.code().value() != code) throw;
        return;
    }
    throw std::logic_error("expected an error");
}

// 记录实际调用的单盘方法。注入点只在第二批的 E04，E03 仍走原有写入路径。
struct Disk final : PosixBranch {
    using PosixBranch::PosixBranch;
    bool fail_once = false;
    void create(const Part &p) override {
        PosixBranch::create(p);
        event("create", p.disk.media_id, p.leaf, p.disk.fs_uuid, p.disk.generation);
    }
    void write_at(const Part &p, Bytes pos, std::string_view data) override {
        PosixBranch::write_at(p, pos, data);
        event("write", p.disk.media_id, pos, data);
    }
    void sync(const Part &p) override {
        if (fail_once) {
            fail_once = false;
            event("sync", p.disk.media_id, "EIO");
            throw std::system_error(EIO, std::generic_category(), "demo E04");
        }
        PosixBranch::sync(p);
        event("sync", p.disk.media_id, "ok");
    }
    std::string read_at(const Part &p, Bytes pos, Bytes n) const override {
        try {
            auto data = PosixBranch::read_at(p,pos,n);
            event("read", p.disk.media_id, pos, n, data);
            return data;
        } catch (const std::system_error &e) {
            if (e.code().value() == ENODEV) event("offline",p.disk.media_id,pos,n);
            throw;
        }
    }
};
Bytes number(std::string_view s) {
    Bytes v = 0;
    auto r = std::from_chars(s.data(),s.data()+s.size(),v);
    require(r.ec == std::errc{} && r.ptr == s.data()+s.size());
    return v;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 5) throw std::invalid_argument("flow normal|retry|missing 2|4 start count");
    const std::string mode = argv[1];
    const auto width = number(argv[2]), start = number(argv[3]), count = number(argv[4]);
    require((mode=="normal" || mode=="retry" || mode=="missing") &&
            (width==2 || width==4) && start<=64 && count>0 && count<=64);
    const std::string first = "ABCDEFGHIJKLMNOPQRST", second = "uvwxyz", all = first+second;
    const Grant writer{"recorder",true}, reader{"recorder",false};
    Disk a("A"), b("B"), c("C"), d("D");
    std::vector<Branch *> disks{&a,&b,&c,&d};
    disks.resize(width);
    Files files(disks);
    event("begin","create");
    for (auto *disk:disks) {
        auto s = disk->probe();
        require(s.health == Health::ready);
        event("probe", s.disk.media_id, s.disk.fs_uuid, s.disk.generation);
    }
    const auto h = files.create(writer,"stream",4,width);
    event("handle", h.name,h.version,files.stat(reader,h).committed);
    Recorder sdk(files,writer,h);
    FileService service(files,reader);
    auto flush = [&](Bytes id, bool fail) {
        event("begin",fail?"failed":id==41?"first":"second");
        if (fail) {
            b.fail_once = true;
            must_fail(EIO,[&]{sdk.flush();});
        } else {
            auto ack = sdk.flush();
            require(ack.request_id == id && !ack.repeated);
            event("receipt",ack.request_id,ack.prefix);
        }
        auto size = files.stat(reader,h).committed;
        require(size == (id==41 || fail ? 20u:26u) && sdk.occupied()==fail);
        event("state",size,sdk.occupied());
    };
    auto query = [&](bool ok) {
        event("begin",ok?"confirmed":"pending");
        auto q = files.query_write(writer,h,42);
        require(q.committed==ok && q.file_offset_bytes==20 && q.byte_count==6);
        require(q.last_error==(ok?0:EIO));
        if (!ok) event("failure",q.last_error,q.failure_stage,q.failed_media_id);
        event("query",q.target_request_id,q.file_offset_bytes,q.byte_count,q.committed,q.confirmed_bytes);
        if (!ok) {
            auto tail = service.fetch(h,20,6);
            require(tail.empty());
            event("tail",tail.size());
            must_fail(EBUSY,[&]{files.append(writer,h,45,20,"other");});
        }
    };
    sdk.stage(41,first);
    flush(41,false);
    sdk.stage(42,second);
    if (mode=="retry") { flush(42,true); query(false); }
    flush(42,false);
    query(true);
    // 在旧请求和当前文件大小不同的情况下，核对回执和查询语义。
    require(files.query_write(reader,h,41).confirmed_bytes == 26);
    must_fail(ENOENT,[&]{files.query_write(reader,h,99);});
    must_fail(EACCES,[&]{files.query_write({"other",false},h,42);});
    must_fail(ESTALE,[&]{files.query_write(reader,{h.name,2},42);});
    if (mode=="retry") {
        event("begin","duplicate");
        auto ack=files.append(writer,h,42,20,second);
        require(ack.repeated && ack.prefix==26);
        event("duplicate",ack.request_id,ack.prefix,ack.repeated);
        must_fail(EINVAL,[&]{files.append(writer,h,42,20,"UVWXYZ");});
    }
    event("begin","search");
    const auto hits=service.search("tre");
    require(hits.size()==1 && hits.front().name==h.name);
    const auto found=hits.front();
    event("hit",found.name,found.version,files.stat(reader,found).committed);
    event("begin","read");
    auto data=service.fetch(found,start,count);
    require(data==all.substr(std::min<Bytes>(all.size(),start),count));
    event("result",start,count,data.size(),data);
    if (mode=="missing") {
        event("begin","loss");
        b.set_health(Health::offline);
        must_fail(ENODEV,[&]{service.fetch(found,3,7);});
        event("error","ENODEV");
    }
    event("begin","inspect");
    auto pieces=inspect_ranges(files,reader,h);
    auto file=files.stat(reader,h);
    Bytes good=0,missing=0;
    std::string joined;
    for (const auto &p:pieces) {
        auto slice=split(p.start,p.count,file.unit,file.parts.size()).at(0);
        auto disk=file.parts.at(slice.index).disk.media_id;
        require((p.error==ENODEV) == (mode=="missing" && disk=="B"));
        if (p.error) missing+=p.count;
        else {
            good+=p.count;
            require(p.data==all.substr(p.start,p.count));
            joined+=p.data;
        }
        event("range",p.start,p.count,disk,p.error?"ENODEV":"ok",p.data);
    }
    require(good+missing==file.committed && (missing || joined==all));
    event("total",file.committed,good,missing);
    return 0;
} catch (const std::exception &ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
