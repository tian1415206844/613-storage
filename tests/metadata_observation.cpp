// 检查同一批子文件能否说明一份逻辑文件已经提交。
// 父进程保留四个临时目录，子进程使用项目现有的 Files 创建和追加文件。
// 分别在 B 分支的同步接口报错后、原请求重试成功后检查四个子文件。
// 子进程退出，父进程保持原分支不变，新建 Files，再看目录和文件属性。
// 这里只重建进程内的目录，使用普通临时文件，不断电，也不接触真实盘组。
// 执行 make baseline，使用 Files(pool) 对照持久化模式。
#include "ext4-reliability/posix_branch.hpp"  // 用临时目录模拟单盘分支。
#include "master/control/files.hpp"         // 使用现有文件控制代码。
#include <cassert>                           // 检查实际结果是否满足预期。
#include <cerrno>                            // 识别 EIO 和 ENOENT。
#include <iostream>                          // 输出本次观察到的内容。
#include <system_error>                      // 接收原型报告的错误。
#include <sys/wait.h>                        // 等待子进程退出。
#include <unistd.h>                          // 提供 fork 和 _exit。

using namespace storage;                     // 下方使用项目定义的类型。
struct TestB : PosixBranch {                 // 只在 B 分支加入原型 T06 同样的错误。
    using PosixBranch::PosixBranch;          // 复用普通分支的临时目录。
    bool fail = false;                       // 默认正常同步。
    void sync(const Part &p) override {      // 只干预额外的同步步骤。
        if (fail)                            // 写入函数内部的同步已正常返回。
            throw std::system_error(EIO, std::generic_category()); // 模拟接口返回错误。
        PosixBranch::sync(p);                // 解除模拟错误后执行原有同步。
    }                                        // 本次同步结束。
};                                           // B 分支的测试替身。

int main() {                                 // 父进程由这里进入。
    PosixBranch a("A"), c("C"), d("D");      // 准备三个正常分支。
    TestB b("B");                            // 第四个分支可以模拟同步报错。
    std::vector<Branch *> pool{&a,&b,&c,&d}; // 按 A、B、C、D 轮转。
    const Grant user{"lab", true};           // 两个进程使用相同身份。
    auto inspect = [&]() {                   // 绕过目录，直接按已知名字读取四段。
        std::string data;                    // 输出时用竖线区分分支。
        for (int i=0; i<4; ++i) {            // 依次检查 A 至 D。
            const auto leaf = "stream.p0" + std::to_string(i+1) + "of04"; // 原型的成员名。
            const Part part{pool[i]->probe().disk,leaf}; // 取得相同的分支身份。
            if (i) data += "|";              // 竖线只用于分隔输出。
            data += pool[i]->read_at(part,0,std::vector<Bytes>{8,8,6,4}[i]); // 读取已知范围。
        }                                    // 收集完四个结果。
        assert(data=="ABCDQRST|EFGHuvwx|IJKLyz|MNOP"); // 检查四段的实际内容。
        return data;                         // 供三个阶段分别打印。
    };                                       // 直接读取结束。
    const pid_t pid = fork();                // 让子进程继承刚创建的四个分支。
    if (pid<0) return 1;                     // 创建进程失败就停止。
    if (pid==0) {                            // 只有子进程负责创建和追加。
        Files files(pool);                   // 建立第一份进程内目录。
        const auto h=files.create(user,"stream",4,4); // 每组四字节，共四个分支。
        files.append(user,h,41,0,"ABCDEFGHIJKLMNOPQRST"); // 确认前二十字节。
        b.fail=true;                         // 让第二批的额外同步返回 EIO。
        try {                                // 记录失败后文件的确认位置。
            files.append(user,h,42,20,"uvwxyz"); // 先写 B 和 C，随后遇到错误。
            return 2;                        // 若调用成功，说明错误没有按预期触发。
        } catch (const std::system_error &e) { // 确认收到预设的错误。
            assert(e.code().value()==EIO);   // 其他错误不能当成本次的观察结果。
        }                                    // 继续查同一个请求。
        const auto first=files.query_write(user,h,42); // 查询首轮结果。
        assert(!first.committed && first.confirmed_bytes==20); // 第二批仍未确认。
        std::cout<<"B.sync=EIO  confirmed="<<first.confirmed_bytes<<"  "<<inspect()<<std::endl; // 输出对照一。
        b.fail=false;                        // 恢复 B 的正常同步。
        files.append(user,h,42,20,"uvwxyz"); // 仍用请求 42，在原位置重试。
        const auto second=files.query_write(user,h,42); // 再取一次确认进度。
        assert(second.committed && second.confirmed_bytes==26); // 两批都已确认。
        std::cout<<"retry=OK    confirmed="<<second.confirmed_bytes<<"  "<<inspect()<<std::endl; // 输出对照二。
        _exit(0);                            // 保留父进程持有的分支目录，结束子进程。
    }                                        // 以下由父进程运行。
    int status=0;                            // 接收子进程的退出结果。
    if (waitpid(pid,&status,0)!=pid || !WIFEXITED(status) || WEXITSTATUS(status)!=0) return 3; // 子进程成功才继续。
    Files fresh(pool);                       // 在原分支上新建聚合层对象。
    const auto count=fresh.list(user).size(); // 查看当前逻辑目录有几项。
    std::cout<<"new Files   entries="<<count<<"     "<<inspect()<<std::endl; // 再次直接读取。
    assert(count==0);                        // 这里显式选择临时模式。
    try {                                    // 用已知文件名和原版本号查属性。
        fresh.stat(user,Handle{"stream",1}); // 查询原来的文件。
        return 4;                            // 若查得到，需要重新检查原型的恢复逻辑。
    } catch (const std::system_error &e) {   // 确认查询失败的原因。
        if (e.code().value()!=ENOENT) return 5; // 排除权限或版本错误。
        std::cout<<"stat(stream,1)=ENOENT"<<std::endl; // 逻辑目录查不到文件。
    }                                        // 父进程退出时原型自动清理四个临时目录。
    return 0;                                // 所有对照均符合本版原型行为。
}                                            // 核对结束。
