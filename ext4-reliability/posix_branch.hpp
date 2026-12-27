#pragma once
#include "interfaces/storage.hpp"

namespace storage {
// 单参数构造使用临时目录。传入已有分支目录时，退出后保留其中的文件。
class PosixBranch : public Branch {
public:
    explicit PosixBranch(std::string id);
    PosixBranch(std::string id, const std::string &existing_root);
    ~PosixBranch() override;
    PosixBranch(const PosixBranch &) = delete;
    PosixBranch &operator=(const PosixBranch &) = delete;

    Status probe() const override { return state_; }
    void create(const Part &part) override;
    void discard(const Part &part) override;
    void write_at(const Part &part, Bytes offset, std::string_view data) override;
    std::string read_at(const Part &part, Bytes offset, Bytes count) const override;
    void sync(const Part &part) override;

    // 以下方法只改变测试状态，用于模拟盘离线和重新接入。
    void set_health(Health state) { state_.health = state; }
    void replace_media() { ++state_.disk.generation; }
private:
    void check(const Part &part, bool writing) const;
    Status state_;
    std::string scratch_;
    int root_;
};
}  // namespace storage
