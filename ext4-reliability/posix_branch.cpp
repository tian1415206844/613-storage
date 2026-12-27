#include "ext4-reliability/posix_branch.hpp"
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <limits>
#include <system_error>
#include <unistd.h>
#include <sys/stat.h>

namespace storage {
namespace {
[[noreturn]] void fail(int code, const char *action) {
    throw std::system_error(code, std::generic_category(), action);
}

struct Descriptor {
    int fd;
    explicit Descriptor(int value) : fd(value) {
        if (fd < 0)
            fail(errno, "openat");
    }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor() { if (fd >= 0) ::close(fd); }
};

void check_range(Bytes offset, Bytes count) {
    constexpr Bytes limit = std::numeric_limits<off_t>::max();
    if (offset > limit || count > limit - offset)
        fail(EOVERFLOW, "file range");
}
}  // namespace

PosixBranch::PosixBranch(std::string id)
    : state_{{id, "fixture-" + id, 1}, Health::ready} {
    char path[] = "/tmp/fs-prototype-XXXXXX";
    if (!::mkdtemp(path))
        fail(errno, "mkdtemp");
    scratch_ = path;
    root_ = ::open(path, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    if (root_ < 0) {
        int error = errno;
        ::rmdir(path);
        fail(error, "scratch directory");
    }
}

PosixBranch::PosixBranch(std::string id, const std::string &existing_root)
    : state_{{std::move(id), {}, 1}, Health::ready}, root_(-1) {
    Descriptor dir(::open(existing_root.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat st{};
    if (::fstat(dir.fd, &st) < 0) fail(errno, "branch identity");
    // 同一台机器的目录实验用设备号与目录 inode 区分分支。实盘接入时由 E01 提供身份。
    state_.disk.fs_uuid = "dir-" + std::to_string(st.st_dev) + "-" + std::to_string(st.st_ino);
    root_ = dir.fd;
    dir.fd = -1;
}

PosixBranch::~PosixBranch() {
    ::close(root_);
    if (scratch_.empty()) return;
    std::error_code ignored;
    std::filesystem::remove_all(scratch_, ignored);
}

void PosixBranch::check(const Part &part, bool writing) const {
    if (!(state_.disk == part.disk))
        fail(ESTALE, "disk identity");
    if (part.leaf.empty() || part.leaf == "." || part.leaf == ".." ||
        part.leaf.find('/') != std::string::npos || part.leaf.find('\0') != std::string::npos)
        fail(EINVAL, "child name");
    if (state_.health == Health::suspect || state_.health == Health::offline)
        fail(ENODEV, "branch unavailable");
    if (writing && state_.health == Health::read_only)
        fail(EROFS, "branch read-only");
}

void PosixBranch::create(const Part &part) {
    check(part, true);
    Descriptor file(::openat(root_, part.leaf.c_str(), O_CREAT | O_EXCL | O_RDWR |
                             O_CLOEXEC | O_NOFOLLOW, 0600));
    if (::fsync(file.fd) < 0 || ::fsync(root_) < 0) {
        int error = errno;
        ::unlinkat(root_, part.leaf.c_str(), 0);
        fail(error, "create sync");
    }
}

void PosixBranch::discard(const Part &part) {
    check(part, true);
    if (::unlinkat(root_, part.leaf.c_str(), 0) < 0 || ::fsync(root_) < 0)
        fail(errno, "discard");
}

void PosixBranch::write_at(const Part &part, Bytes offset, std::string_view data) {
    check(part, true);
    check_range(offset, data.size());
    Descriptor file(::openat(root_, part.leaf.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW));
    while (!data.empty()) {
        ssize_t n = ::pwrite(file.fd, data.data(), data.size(), offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            fail(n < 0 ? errno : EIO, "short write");
        offset += n;
        data.remove_prefix(n);
    }
    // 关闭写入句柄前检查回写错误。
    if (::fdatasync(file.fd) < 0)
        fail(errno, "writeback");
}

std::string PosixBranch::read_at(const Part &part, Bytes offset, Bytes count) const {
    check(part, false);
    check_range(offset, count);
    Descriptor file(::openat(root_, part.leaf.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    struct stat st{};
    if (::fstat(file.fd, &st) < 0) fail(errno, "stat child");
    if (!S_ISREG(st.st_mode)) fail(EINVAL, "expected regular child");
    std::string data(count, '\0');
    Bytes done = 0;
    while (done < count) {
        ssize_t n = ::pread(file.fd, data.data() + done, count - done, offset + done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            fail(n < 0 ? errno : EIO, "missing bytes");
        done += n;
    }
    return data;
}

void PosixBranch::sync(const Part &part) {
    check(part, true);
    Descriptor file(::openat(root_, part.leaf.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    if (::fdatasync(file.fd) < 0)
        fail(errno, "fdatasync");
}
}  // namespace storage
