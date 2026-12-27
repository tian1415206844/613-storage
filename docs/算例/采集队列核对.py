"""复用采集示例的取数和队列函数。寄存器与 write 返回值由内存模拟。"""
from pathlib import Path
import argparse
import re
import subprocess
import tempfile

DEFAULT_APP = Path(__file__).resolve().parents[3] / "app/app"


def functions(app, source, names):
    text = (app / source).read_text()
    for name in names:
        # 按函数名和顶格结束括号提取，缺少定义或名称重复时停止。
        found = re.findall(r"^(?:int|void)\s+" + name + r"\s*\([^;{}]*\)\s*\{.*?^\}", text, re.M | re.S)
        if len(found) != 1:
            raise ValueError(f"{source}: {name}")
        yield found[0]


setup = r"""
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "queue.h"

enum { PCIE_BUF_RD, PCIE_BUF_WR, PCIE_BUF_NUM_REG };
static uint32_t regs[3];
static CIR_QUEUE g_cqVideoPcieBuff[1];
static int calls, result, published;
static uint32_t regRead32(uint64_t bar, unsigned index) {
    assert(!bar && index < 3);
    return regs[index];
}
static void regWrite32(uint64_t bar, unsigned index, uint32_t value) {
    assert(!bar && index == PCIE_BUF_RD);
    regs[index] = value;
    published++;
}
static int test_write(int fd, const char *data, int length) {
    assert(fd == 99 && length == 6 && memcmp(data,"uvwxyz",6) == 0);
    calls++;
    if (result < 0) errno = EIO;
    return result;
}
#define write test_write
"""

cases = r"""
#undef write
static void observe(int available, int return_value) {
    struct { char slot[4][8]; Q_DATA_INFO info[4]; } q = {0};
    memcpy(q.slot[0], "uvwxyz", 6);
    q.info[0].iDataLen = 6;
    g_cqVideoPcieBuff[0] = (CIR_QUEUE){
        .iBufNum=4, .iBufSize=8, .pMemAddr=(char*)&q, .iInitOk=1
    };
    regs[PCIE_BUF_RD]=0;
    regs[PCIE_BUF_WR]=available;
    regs[PCIE_BUF_NUM_REG]=4;
    calls=0;
    published=0;
    result=return_value;
    rcd_h265(99,0);
    printf("ready=%d calls=%d result=%d rd=0->%u publish=%d\n",
           available,calls,result,regs[PCIE_BUF_RD],published);
    assert(calls == available);
    // 核对样例当前的控制流。修改样例后，重新判定少写时应保留的范围。
    assert(published == available && regs[PCIE_BUF_RD] == (unsigned)available);
}
int main(void) {
    observe(1,6);
    observe(1,4);
    observe(1,-1);
    observe(0,0);
}
"""


def main():
    parser = argparse.ArgumentParser(description="用本地采集示例核对队列读指针")
    parser.add_argument("source", nargs="?", type=Path, default=DEFAULT_APP,
                        help="含 queue.c、pcie_com.c、sequential_unload.c 和 queue.h 的目录")
    app = parser.parse_args().source.resolve()
    for name in ("queue.c", "pcie_com.c", "sequential_unload.c", "queue.h"):
        if not (app / name).is_file():
            parser.error(f"缺少 {name}，请指定本地采集示例所在目录")
    code = [setup, *functions(app, "queue.c", ("CirQueueGetRdBuf", "CirQueueRdBufEnd")),
            *functions(app, "pcie_com.c", ("get_buf_data", "get_data_end")),
            *functions(app, "sequential_unload.c", ("rcd_h265",)), cases]
    with tempfile.TemporaryDirectory() as work:
        exe = Path(work) / "check"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(app),
                        "-x", "c", "-", "-o", str(exe)], input="\n".join(code), text=True, check=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    main()

