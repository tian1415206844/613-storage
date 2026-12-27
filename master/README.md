# 主节点

应用读写一个文件，主节点决定各分支分别做什么。

[control](control/README.md) 接受操作，[aggregation](aggregation/README.md) 换算位置，[metadata](metadata/README.md) 保存确认依据，[recovery](recovery/README.md) 负责在重开时检查数据。

按文件操作查 F01 至 F08。F09 属于从节点之间的消息。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
