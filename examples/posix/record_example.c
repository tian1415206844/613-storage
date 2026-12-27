/*
 * 一份文件从创建到回读
 *
 * 程序把两批采集内容存进同一份新文件。为了能看清每个字节，
 * 第一批用 A 到 T 这 20 个字母，第二批用 uvwxyz 这 6 个字母。
 * 写完后，请求系统同步文件数据，再查文件大小，应该一共 26 字节。
 * 最后跳过前 24 字节，申请读取 8 字节。文件只剩 y 和 z，所以只取到 2 字节。
 * 核对内容、关闭文件。退出码 0 表示结果符合预期，1 表示操作或核对失败，2 表示用法有误。
 *
 * 这是主节点同机程序的普通文件调用示例。应用只传文件路径，不指定盘号。
 * 运行前先确认目录存在、允许写入，且目标挂载已就绪。示例会保留新文件。
 * 同名文件已存在时，程序直接报错退出，不会覆盖原文件。
 *
 * 编译  cc -std=c11 -Wall -Wextra -O2 record_example.c -o record_example
 * 运行  ./record_example stream.bin
 * 上述命令在当前目录创建 stream.bin。也可把参数改为已授权目录下的新文件路径。
 */
#define _POSIX_C_SOURCE 200809L             // 让系统头文件声明 pread、fdatasync 等标准接口。
#define _FILE_OFFSET_BITS 64                // 在支持此设置的 Linux 系统上使用 64 位文件偏移。
#include <errno.h>                          // errno 存放失败原因，EINTR 表示调用被信号中断。
#include <fcntl.h>                          // 声明 open 及创建、独占、读写等打开选项。
#include <stdio.h>                          // 提供 printf、fprintf、puts 和 perror，用于显示结果或错误。
#include <string.h>                         // 提供 memcmp，用于逐字节比较读到的内容。
#include <sys/stat.h>                       // 提供 fstat 和存放文件属性的 struct stat。
#include <unistd.h>                         // 声明 write、fdatasync、pread、close 等函数。

// 写完一整批数据。fd 指向打开的文件，data 指向本批开头，count 是本批总字节数。
static int write_batch(int fd, const char *data, size_t count) { // 执行一次批量写入，成功返回 0。
    size_t done = 0;                        // 本批已经写入的字节数，开始时还没写。
    while (done < count) {                  // 只要还有字节没写完，就继续。
        ssize_t n = write(fd, data + done, count - done); // 跳过已写部分，只提交剩余内容。
        if (n < 0 && errno == EINTR) {      // 信号在这次调用写入任何字节之前将它打断。
            continue;                       // 保持 done 不变，再试同一段。
        }                                   // 中断情况处理完毕。
        if (n <= 0) {                       // 写入出错，或还有数据却没有进展。
            if (n == 0) {                   // 申请量大于零，但系统返回了零。
                errno = EIO;                // 示例将无进展视为读写错误，避免无限循环。
            }                               // 其他错误保留系统给出的原因。
            perror("write");                // 在错误输出中打印写入失败的原因。
            fprintf(stderr, "accepted: %zu bytes in this batch\n", done); // 报出本批已写的数量。
            return -1;                      // 交给主程序处理，不从头重写整批。
        }                                   // 走到这里时，至少写入了一个字节。
        done += (size_t)n;                  // 只按实际返回量前进。例如申请 6、写了 4，就再补 2。
    }                                       // 本批的字节已经全部交给系统。
    printf("write: %zu bytes\n", done);     // 显示本批实际写入量，两次分别为 20 和 6。
    return 0;                               // 告诉主程序本批写完了，文件同步稍后单独执行。
}                                           // 写一批数据的函数结束。

int main(int argc, char **argv) {            // 程序从这里开始。argc 是参数个数，argv 保存参数文字。
    if (argc != 2) {                        // 应有程序名和新文件路径两项。
        fprintf(stderr, "usage: %s NEW_FILE\n", argv[0]); // 告诉调用者还需要一个文件路径。
        return 2;                           // 参数有误，尚未打开任何文件。
    }                                       // 后续使用 argv[1] 作为新文件路径。

    // 只新建、允许读写。0640 表示属主可读写、同组可读，实际权限还受系统设置影响。
    int fd = open(argv[1], O_CREAT | O_EXCL | O_RDWR, 0640); // 同名时拒绝创建，成功时得到文件描述符。
    if (fd < 0) {                           // 负数表示没有成功打开文件。
        perror("open");                     // 提示文件已存在、目录不存在或权限不足等原因。
        return 1;                           // 没有可用的文件描述符，直接退出。
    }                                       // 接下来所有操作都使用这个 fd。
    int result = 1;                         // 先按失败处理，只有核对无误才改成成功。
    struct stat info;                       // 准备存放文件属性，稍后从中读取总长度。
    char buf[8];                            // 准备 8 个字节的接收空间，只使用实际读到的部分。

    if (write_batch(fd, "ABCDEFGHIJKLMNOPQRST", 20) < 0) { // 第一批从偏移 0 写入 20 字节。
        goto finish;                        // 写入失败时跳到统一关闭文件的位置。
    }                                       // 第一批写完，顺序写的位置来到偏移 20。
    if (write_batch(fd, "uvwxyz", 6) < 0) {  // 第二批紧接第一批，写入 6 字节。
        goto finish;                        // 失败时保留文件，交由调用者核对。
    }                                       // 两批合计 26 字节，不含 C 字符串末尾的结束符。

    if (fdatasync(fd) < 0) {                // 等待文件数据及后续读取所需的元数据同步完成。
        perror("fdatasync");                // 同步失败时输出原因，不能据此推断已写内容自动撤销。
        goto finish;                        // 停止后续成功流程，保留文件供核对。
    }                                       // 本次文件数据同步调用已成功，目录项持久化另行处理。
    puts("fdatasync: 0");                   // 打印返回结果 0，表示同步成功。
    if (fstat(fd, &info) < 0) {             // 通过 fd 查询文件当前属性，把结果放到 info。
        perror("fstat");                    // 打印查询失败原因。
        goto finish;                        // 查询失败时不能使用 info 中的值。
    }                                       // 现在可以读取文件属性。
    printf("size: %lld bytes\n", (long long)info.st_size); // 输出文件当前大小，单位为字节。
    if (info.st_size != 26) {               // 核对文件大小是否恰好是 20 加 6。
        fputs("unexpected file size\n", stderr); // 提示实际长度不符合预期。
        goto finish;                        // 长度不符，按失败处理。
    }                                       // 长度核对完成，接下来检查尾部内容。

    size_t got = 0;                         // 到目前为止，本次读取累计拿到了 0 字节。
    while (got < sizeof buf) {              // 接收区还没装满时，继续尝试读取。
        ssize_t n = pread(fd, buf + got, sizeof buf - got, (off_t)(24 + got)); // 首次从 24 读 8，随后接着读。
        if (n < 0 && errno == EINTR) {      // 读取在返回数据前被信号打断。
            continue;                       // 在相同位置重新读取。
        }                                   // 已排除可直接重试的中断。
        if (n < 0) {                        // 其他负返回值表示读取失败。
            perror("pread");                // 输出读取失败原因。
            goto finish;                    // 读错误不能当成正常文件末尾。
        }                                   // n 现在是非负数。
        if (n == 0) {                       // 本次仍申请了数据，返回 0 表示已到文件末尾。
            break;                          // 停止读取，不向空位填入虚构的数据。
        }                                   // 正数表示这次确实读到了内容。
        got += (size_t)n;                   // 下一次从更靠后的位置读，结果放在已有内容之后。
    }                                       // 已到末尾或接收区已满。
    printf("pread from 24: %zu bytes, %.*s\n", got, (int)got, buf); // 只显示已读到的字母。
    if (got == 2 && memcmp(buf, "yz", 2) == 0) { // 先检查字节数，再比对两个字母。
        result = 0;                         // 长度和内容都正确，准备返回成功。
    } else {                                // 实际读回结果与预期不一致。
        fputs("unexpected file tail\n", stderr); // 显示尾部核对失败，result 保持为 1。
    }                                       // 正常流程进入统一的关闭步骤。

finish:                                     // 打开成功后的正常和失败流程都走到这里。
    if (close(fd) < 0) {                    // 关闭本次打开的文件描述符并检查结果。
        perror("close");                    // 记录关闭错误，不对相同编号盲目再次关闭。
        return 1;                           // 即使此前内容正确，关闭报错也返回失败。
    }                                       // 文件已关闭，文件内容保留在指定路径下。
    return result;                          // 返回 0 表示全部成功，1 表示此前有错误。
}                                           // 主程序结束。
