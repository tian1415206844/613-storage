# 613 存储开发包

主节点把分散在多个分支上的内容组织成一个文件。应用按文件名和字节位置访问，聚合层负责确定读写哪个子文件、这次写入能确认到哪里，以及进程重启后怎样恢复目录。

**当前可运行的程序有两条路径。** 普通文件示例直接使用 Linux 文件接口。聚合层原型通过 C++ 函数调用，在同一个 ext4 文件系统下用四个目录模拟四个分支。两者用同一组数据，方便逐项比较。把标准文件调用接入统一挂载点属于后续集成工作。

| 开发时要查什么 | 从哪里进入 |
|---|---|
| 本机应用怎样接入，各个调用由谁处理 | [按核对表查 22 行本地接口](开发包代码与接口对照简表.md) |
| 模块位置、函数、参数、已有代码和分工 | [代码目录与函数索引](第一版代码目录与函数索引.md) · [接口字段表](interfaces/接口字段设计.md) |
| 任务重开、同步失败、重试 | [按步骤运行](docs/开发记录/02_从写入到恢复.md) · [可运行示例](examples/restart.cpp) |
| 聚合层下一步的工作和交接条件 | [开发计划](docs/开发记录/01_聚合层开发计划.md) |
| 实际执行过哪些检查 | [实验记录](docs/开发记录/03_实验记录.md) · [结果报告](docs/开发记录/04_恢复结果报告.md) · [原始输出](docs/开发记录/输出/) |

## 编译与运行

使用 Linux、支持 C++17 的编译器、GNU Make、OpenSSL 开发头文件和 Python 3.9 以上版本。Ubuntu 对应软件包为 `build-essential`、`libssl-dev`、`python3`。在本目录运行，普通用户即可。六组 Python 独立样例需要所在文件系统允许用户扩展属性。

```sh
make -j4
make -s verify
```

`make -s posix-check` 单独检查标准调用和部分写入。`make -s check` 检查布局、失败重试和并发。`make -s baseline` 观察只在内存里保存目录时的结果。`make -s recovery-check` 检查持久化恢复。`make -s flow` 生成 `build/采集与回读演示.html`。`make -s stages-check` 运行独立的恢复规则样例。

标准检查依赖 C/C++、OpenSSL 和 Python 标准库。另行生成 Excel 时需要 XlsxWriter，生成演示说明 PDF 时需要 WeasyPrint 和中文字体。Ubuntu 可选软件包为 `python3-xlsxwriter`、`weasyprint`、`fonts-noto-cjk`。先执行 `make flow`，再运行 `python3 examples/flow/catalog.py` 或 `python3 examples/flow/guide.py`。

[补充算例](docs/算例/README.md) 可用 `make -s example-check` 核对范围和布局。采集队列脚本需要单独提供配套采集示例，只在持有该示例源码时运行。

## 先观察一批写入

```sh
make -s build/restart
work=$(mktemp -d build/session.XXXXXX)
task="$work/task"
build/restart new "$task"
build/restart fail "$task"
build/restart show "$task"
cat "$task/meta/manifest.v1"
build/restart retry "$task"
build/restart show "$task"
build/restart retry "$task"
```

每条命令启动一个新进程。先写入 20 字节，再追加 6 字节并让 B 分支的同步返回错误。此时清单中第 42 号请求可查，文件只能读出 20 字节。按原号重试后可读 26 字节。再试一次返回 `repeated=1`，长度仍为 26。

## 目录约定

- [master](master/README.md) 管理统一目录、条带拆分、任务清单和恢复。单份清单、单写入者、固定布局。任务目录和各分支目录应相互独立，由同一个可信进程管理。
- [interfaces](interfaces/README.md) 定义跨模块类型和字段。[ext4-reliability](ext4-reliability/README.md) 提供单盘普通文件适配。[platform](platform/README.md) 定义设备直传的调用形式。
- [node-sdk](node-sdk/README.md)、[server](server/README.md)、[client](client/README.md)、[ground-tools](ground-tools/README.md) 分别演示采集、检索与读取、选取结果、地面范围核对。
- [examples](examples/README.md) 供逐步运行。[tests](tests/README.md) 保存可重复检查的程序。[docs](docs/README.md) 说明设计、证据与后续工作。编译和演示产生的临时内容都放在 `build/`。

接手时先在独立分支上改一个模块。接口变化同步更新字段表、调用方和对应测试。提交时列出受影响的接口号、复现命令和实际输出。只提交源文件及必要的说明和样例，实验盘数据和构建产物留在本地。
