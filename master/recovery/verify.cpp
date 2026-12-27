// 重开任务时逐条核对子文件。某一批不完整就停止打开，避免公布错误长度。
#include "master/control/files.hpp"
#include <algorithm>
#include <cerrno>
#include <memory>
#include <openssl/evp.h>
#include <system_error>

namespace storage {
void Files::verify_restored() const {
    for (const auto &[name, entry] : catalog_) {
        const auto &file = entry.file;
        const Grant reader{entry.owner, false};
        // 即使文件为空，也要确认每个成员的身份、可用性和子文件名。
        for (const auto &part : file.parts)
            resolve(part).read_at(part, 0, 0);

        for (const auto &[id, request] : entry.requests) {
            if (!request.published) continue; // 待确认的尾部可能只写了一部分
            std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>
                ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
            auto check = [](bool ok) {
                if (!ok) throw std::system_error(EIO, std::generic_category(), "verify digest");
            };
            check(ctx && EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) == 1);
            // 分块校验，避免按清单中的整批长度一次性申请内存。
            for (Bytes pos = 0; pos < request.count;) {
                const auto count = std::min<Bytes>(65536, request.count - pos);
                auto bytes = read(reader, file.handle, request.offset + pos, count);
                check(bytes.size() == count && EVP_DigestUpdate(ctx.get(), bytes.data(), count) == 1);
                pos += count;
            }
            unsigned char bytes[EVP_MAX_MD_SIZE];
            unsigned size = 0;
            check(EVP_DigestFinal_ex(ctx.get(), bytes, &size) == 1 && size == 32);
            std::string hex;
            for (unsigned i = 0; i < size; ++i) {
                hex += "0123456789abcdef"[bytes[i] >> 4];
                hex += "0123456789abcdef"[bytes[i] & 15];
            }
            if (hex != request.digest)
                throw std::system_error(EBADMSG, std::generic_category(), name + " request " +
                                        std::to_string(id) + " content mismatch");
        }
    }
}
}  // namespace storage
