# 单盘文件适配

[posix_branch.cpp](posix_branch.cpp) 实现 E01 至 E04 的目录版适配。单参数构造创建临时目录，双参数构造打开已有目录。后一种用法保留文件。

probe 报告身份，create 和 discard 独占创建或撤销，write_at、read_at 定位读写，sync 同步单个子文件。写入函数自身也执行 fdatasync。

单盘侧只对本分支作答。原文件确认长度由主节点决定。[检查](checker/README.md) 与 [布局保护](protection/README.md) 为协作设计。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
