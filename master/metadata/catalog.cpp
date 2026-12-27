// 一份可读的任务清单包含布局、已确认范围和写请求结果。发布时整份替换。
#include "master/metadata/catalog.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <iomanip>
#include <limits>
#include <locale>
#include <openssl/sha.h>
#include <set>
#include <sstream>
#include <system_error>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace storage::metadata {
namespace {
constexpr char filename[] = "manifest.v1";
constexpr std::size_t max_bytes = 8 * 1024 * 1024;

[[noreturn]] void fail(int code, const char *reason) {
    throw std::system_error(code, std::generic_category(), reason);
}
struct Fd {
    int fd;
    explicit Fd(int value) : fd(value) {
        if (fd < 0) fail(errno, "open manifest");
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() { if (fd >= 0) ::close(fd); }
};
void require(bool ok) {
    if (!ok) fail(EBADMSG, "invalid manifest");
}

std::string encode(const Table &table, std::uint64_t sequence) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "catalog-v1 " << sequence << ' ' << table.size() << '\n';
    for (const auto &[name, e] : table) {
        const auto &f = e.file;
        out << "file " << std::quoted(name) << ' ' << std::quoted(e.owner) << ' '
            << f.handle.version << ' ' << f.unit << ' ' << f.committed << ' '
            << f.parts.size() << ' ' << e.requests.size() << '\n';
        for (const auto &p : f.parts)
            out << "part " << std::quoted(p.disk.media_id) << ' ' << std::quoted(p.disk.fs_uuid)
                << ' ' << p.disk.generation << ' ' << std::quoted(p.leaf) << '\n';
        for (const auto &[id, r] : e.requests)
            out << "request " << id << ' ' << r.offset << ' ' << r.count << ' '
                << r.digest << ' ' << r.published << ' ' << r.last_error
                << ' ' << std::quoted(r.failure_stage) << ' ' << std::quoted(r.failed_media_id) << '\n';
    }
    if (!out) fail(EIO, "encode manifest");
    auto body = out.str();
    if (body.size() > max_bytes - 65) fail(EFBIG, "manifest capacity");
    return digest(body) + "\n" + body;
}

// 请求号由调用方指定，数字大小并不表示写入顺序。按起点核对连续范围。
void check_ranges(const Entry &e) {
    std::map<Bytes, Bytes> ranges;
    for (const auto &[id, r] : e.requests) {
        if (r.published)
            require(r.last_error == 0 && ranges.emplace(r.offset, r.count).second);
        else
            require(r.offset == e.file.committed && e.pending == id);
    }
    Bytes cursor = 0;
    for (auto [offset, count] : ranges) {
        require(offset == cursor);
        cursor += count;
    }
    require(cursor == e.file.committed);
}

Table decode(const std::string &bytes, std::uint64_t &sequence) {
    require(bytes.size() > 65 && bytes[64] == '\n' &&
            bytes.compare(0, 64, digest(std::string_view(bytes).substr(65))) == 0);
    std::istringstream in(bytes.substr(65));
    in.imbue(std::locale::classic());
    std::string tag;
    std::size_t files;
    require((in >> tag >> sequence >> files) && tag == "catalog-v1" && sequence);
    Table table;
    std::set<std::pair<std::string, std::string>> children;
    for (std::size_t i = 0; i < files; ++i) {
        Entry e{};
        auto &f = e.file;
        auto &name = f.handle.name;
        std::size_t width, requests;
        require((in >> tag >> std::quoted(name) >> std::quoted(e.owner) >> f.handle.version
                 >> f.unit >> f.committed >> width >> requests) && tag == "file");
        require(valid_name(name) && !e.owner.empty() && f.handle.version == 1 &&
                f.unit && width && width <= 99);
        std::set<std::string> members;
        for (std::size_t j = 0; j < width; ++j) {
            Part p{};
            require((in >> tag >> std::quoted(p.disk.media_id) >> std::quoted(p.disk.fs_uuid)
                     >> p.disk.generation >> std::quoted(p.leaf)) && tag == "part");
            require(!p.disk.media_id.empty() && !p.disk.fs_uuid.empty() &&
                    members.insert(p.disk.media_id).second && p.leaf == child_name(name, j, width)
                    && children.emplace(p.disk.media_id, p.leaf).second);
            f.parts.push_back(std::move(p));
        }
        for (std::size_t j = 0; j < requests; ++j) {
            Request r{};
            std::uint64_t id;
            require((in >> tag >> id >> r.offset >> r.count >> r.digest >> r.published
                     >> r.last_error >> std::quoted(r.failure_stage) >> std::quoted(r.failed_media_id))
                    && tag == "request");
            if (r.last_error)
                require((r.failure_stage == "write_at" || r.failure_stage == "sync") &&
                        members.count(r.failed_media_id));
            else
                require(r.failure_stage.empty() && r.failed_media_id.empty());
            require(id && r.count && r.count <= std::numeric_limits<Bytes>::max() - r.offset
                    && r.digest.size() == 64 && r.digest.find_first_not_of("0123456789abcdef")
                    == std::string::npos && r.last_error >= 0 && e.requests.emplace(id, r).second);
            if (!r.published) {
                require(!e.pending);
                e.pending = id;
            }
        }
        check_ranges(e);
        const auto key = name;
        require(table.emplace(key, std::move(e)).second);
    }
    // 拒绝多余记录、带符号的无符号字段和其他非标准写法。
    require(encode(table, sequence) == bytes);
    return table;
}
}  // namespace

std::string digest(std::string_view data) {
    unsigned char raw[SHA256_DIGEST_LENGTH];
    if (!::SHA256(reinterpret_cast<const unsigned char *>(data.data()), data.size(), raw))
        fail(EIO, "digest");
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto b : raw) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

bool valid_name(const std::string &name) {
    return !name.empty() && name.size() <= 220 && name != "." && name != ".." &&
           name.find('/') == std::string::npos && name.find('\0') == std::string::npos;
}
std::string child_name(const std::string &name, unsigned index, unsigned width) {
    if (width == 1) return name;
    char suffix[24];
    std::snprintf(suffix, sizeof(suffix), ".p%02uof%02u", index + 1, width);
    return name + suffix;
}

Store::Store(const std::string &directory)
    : dir_(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) {
    if (dir_ < 0) fail(errno, "task directory");
    if (::flock(dir_, LOCK_EX | LOCK_NB) < 0) {
        int error = errno;
        ::close(dir_);
        fail(error, "task already in use");
    }
}
Store::~Store() { ::close(dir_); }

Table Store::start(Start mode) {
    if (mode == Start::create) {
        struct stat st{};
        if (::fstatat(dir_, filename, &st, AT_SYMLINK_NOFOLLOW) == 0)
            fail(EEXIST, "existing manifest");
        if (errno != ENOENT) fail(errno, "check manifest");
        save({});
        return {};
    }
    Fd input(::openat(dir_, filename, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat st{};
    if (::fstat(input.fd, &st) < 0) fail(errno, "stat manifest");
    require(S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= off_t(max_bytes));
    std::string bytes(st.st_size, '\0');
    for (std::size_t pos = 0; pos < bytes.size();) {
        auto n = ::read(input.fd, bytes.data() + pos, bytes.size() - pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) fail(n < 0 ? errno : EBADMSG, "read manifest");
        pos += n;
    }
    return decode(bytes, sequence_);
}

void Store::check() const {
    if (uncertain_) fail(EIO, "reopen task before use");
}
void Store::save(const Table &table) {
    check();
    if (sequence_ == std::numeric_limits<std::uint64_t>::max()) fail(EOVERFLOW, "sequence");
    auto bytes = encode(table, sequence_ + 1);
    // 临时文件放在同一个目录。进程若中途退出，恢复时只读取正式文件。
    std::string tmp;
    int fd;
    unsigned attempt = 0;
    do {
        tmp = ".manifest-" + std::to_string(::getpid()) + "-" + std::to_string(++attempt);
        fd = ::openat(dir_, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    } while (fd < 0 && errno == EEXIST && attempt < 1024);
    Fd output(fd);
    try {
        for (std::size_t pos = 0; pos < bytes.size();) {
            auto n = ::write(fd, bytes.data() + pos, bytes.size() - pos);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) fail(n < 0 ? errno : EIO, "write manifest");
            pos += n;
        }
        if (::fsync(fd) < 0) fail(errno, "sync manifest");
        output.fd = -1;
        if (::close(fd) < 0) fail(errno, "close manifest");
        if (::renameat(dir_, tmp.c_str(), dir_, filename) < 0) fail(errno, "publish manifest");
    } catch (...) {
        ::unlinkat(dir_, tmp.c_str(), 0);
        throw;
    }
    // 换名后的目录同步若失败，磁盘上可能已经是新版。暂停访问，保留两边的数据。
    uncertain_ = true;
    if (::fsync(dir_) < 0) fail(errno, "sync task directory");
    ++sequence_;
    uncertain_ = false;
}
}  // namespace storage::metadata
