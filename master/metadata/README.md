# 任务清单

[catalog.hpp](catalog.hpp) 定义每份文件的 Entry、每批写入的 Request 以及管理整张表的 Store。

[catalog.cpp](catalog.cpp) 中 start 区分创建与重开，save 依次写临时文件、同步、改名、同步目录。decode 检查清单格式，check_ranges 检查已确认范围是否从 0 连续覆盖到文件末尾。

单个任务使用一个独立目录，正式文件名为 manifest.v1。清单上限 8 MiB，整份替换。M05、M07、M08 检查发布失败、互斥、损坏。

[开发包](<../../README.md>) · [函数索引](<../../第一版代码目录与函数索引.md>)
