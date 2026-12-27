# 单盘检查交接

E05 的 [Recovery::inspect](../../interfaces/extensions.hpp) 是接口声明。

单盘检查结果包含介质身份、读写能力、异常对象与证据编号。主节点根据文件布局判定影响范围。

目录保留作单盘侧实现位置。聚合层接回检查见 master/recovery。

[开发包](<../../README.md>) · [函数索引](<../../第一版代码目录与函数索引.md>)
