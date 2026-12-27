# 文件操作

[files.hpp](files.hpp) 列出调用形式，[files.cpp](files.cpp) 串起 F01 至 F05。

create 登记布局，open、list、stat 取回文件信息。append 先保存本批计划，再按分支写入和同步。read 只给出已确认内容。query_write 返回指定请求的状态，sync_to 核对该请求的提交结果。

F06 和 F07 仍在设计。改动追加、查询或同步规则后执行 make check 和 make recovery-check。

[开发包](<../../README.md>) · [函数索引](<../../第一版代码目录与函数索引.md>)
