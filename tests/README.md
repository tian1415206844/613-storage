# 运行检查

[check.cpp](check.cpp) 的 T01 至 T08 覆盖布局、创建撤销、访问控制、重试、离线和并发。[short_write.py](short_write.py) 只调整自身单文件上限，验证普通写入返回量。

[metadata_observation.cpp](metadata_observation.cpp) 保留进程内目录作为对照。[recovery.cpp](recovery.cpp) 的 M01 至 M11 在独立目录测试持久化恢复。测试信号只发给写入子进程自身。

[metadata_stages.py](metadata_stages.py) 是六组独立规则样例，输出见 [metadata_stages.txt](metadata_stages.txt)。执行 make -s verify 运行全套检查。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
