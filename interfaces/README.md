# 公共类型与接口

[storage.hpp](storage.hpp) 定义 File、Part、Slice、Receipt 和单盘 Branch。[extensions.hpp](extensions.hpp) 给出跨节点传输、单盘检查与媒体处理的声明。

[接口字段设计](接口字段设计.md) 按请求、回执、字段和组合对象编排。[接口草案](接口草案.json) 按 24 个接口组保存分工和进度。字段名称以字段设计为准。

调整字段后执行 make flow-check。生成表格用 make flow 和 python3 examples/flow/catalog.py，另需 XlsxWriter。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
