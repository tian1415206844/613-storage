# 复算条带位置、回执与缺失范围

[范围核对.cpp](范围核对.cpp) 直接调用开发工作区里的 `Files`、`split` 和 `inspect_ranges`。运行程序会创建四个独立的临时目录，并在退出时清理。每次读取都与原字符串相同位置的内容比较。位置从零开始，偏移量与长度的单位均为字节。

在开发包根目录执行下列命令。make 使用当前的文件控制、清单、恢复和单盘模块编译。两个程序分别核对读取结果和布局计算。

```sh
make -s example-check
```

## 本次输出

```text
offset 3 count 7 => DEFGHIJ (7)
  3 -> A local 3 length 1
  4 -> B local 0 length 4
  8 -> C local 0 length 2
offset 17 count 1 => R (1)
  17 -> A local 5 length 1
offset 4 count 4 => EFGH (4)
  4 -> B local 0 length 4
offset 18 count 7 => ST (2)
  18 -> A local 6 length 2
offset 20 count 1 =>  (0)
offset 7 count 0 =>  (0)
offset 3 count 1 => D (1)
  3 -> A local 3 length 1
offset 0 count 20 => ABCDEFGHIJKLMNOPQRST (20)
  0 -> A local 0 length 4
  4 -> B local 0 length 4
  8 -> C local 0 length 4
  12 -> D local 0 length 4
  16 -> A local 4 length 4
offset 14 count 5 => OPQRS (5)
  14 -> D local 2 length 2
  16 -> A local 4 length 3
replay=1 receipt=20 current=26
range 0 count 4 data ABCD errno 0
range 4 count 4 data  errno 19
range 8 count 4 data IJKL errno 0
range 12 count 4 data MNOP errno 0
range 16 count 4 data QRST errno 0
range 20 count 4 data  errno 19
range 24 count 2 data yz errno 0
readable=18 missing=8
```

`local` 是单个子文件的起点，`length` 是这次在该子文件读出的数量。`replay=1` 表示请求已处理，`receipt` 是那一次写完时的确认长度，`current` 来自当前文件属性。最后将 B 的状态设为离线。本机错误号 19 对应 ENODEV，表示设备不可用。输出中缺失的两段各 4 字节，其余 18 字节逐字节比对通过。

[负责位置换算的代码](../../master/aggregation/layout.cpp) · [查看用例](../../tests/check.cpp)

## 核对按盘保留量、连续进度与多段位置

[布局推演.cpp](布局推演.cpp) 使用原型的 split 算出每段位置。第一项按 4 种盘数、4 种分组和 129 种长度对照“整轮＋余量”公式。第二项给出每个分支从头已同步的数量，按单元顺序找连续终点。第三项给定旧段 [0,4)、新段 [4,20) 和内存中的模拟子文件内容，逐个核对 20 × 21 ÷ 2 ＝ 210 个非空范围。这三项是布局计算，故障时的授权撤销与实际介质切换另按设备流程检查。

```sh
make -s build/layouts
build/layouts
```

本次输出如下。

```text
prefix=10 amounts 4 4 2 0
prefix=18 amounts 6 4 4 4
prefix=20 amounts 8 4 4 4
prefix=26 amounts 8 8 6 4
prefix cases=2064
contiguous 4 -> 20
two-segment ranges=210 [3,10)=DEFGHIJ [17,18)=R
```

## 采集队列与外部示例

[采集队列核对.py](采集队列核对.py) 用内存模拟寄存器和 write 的返回值，观察示例在完整写入、部分写入、报错和空队列时是否推进读指针。输入包括 queue.c、queue.h、pcie_com.c 和 sequential_unload.c。只在持有相应版本的可信示例源码时单独运行。

```sh
python3 docs/算例/采集队列核对.py ../app/app
```

参数指向本地示例源码目录。开发包只保留核对脚本。普通编译、恢复检查和布局计算均可独立完成。

本机使用配套采集示例运行脚本。在队列有数据时，模拟写入结果为 6、4 和 −1，三次都观察到读指针从 0 前进到 1。空队列时没有调用写入，读指针保持 0。这里的 4 表示一批 6 字节只写入了前 4 个，−1 表示写入报错。接入应用需要区分这三种结果，保留仍待处理的内容。聚合层提供请求状态，采集端决定何时释放缓冲区。

[补充算例输出](../开发记录/输出/09_补充算例.txt) · [检查原请求](../../master/control/files.cpp#L233)
