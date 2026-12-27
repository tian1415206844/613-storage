# 普通文件示例

[record_example.c](record_example.c) 使用 open、write、fdatasync、fstat、pread、close。

write_batch 按实际写入量继续写。示例程序拒绝覆盖同名文件。make posix-check 在隔离目录核对全文，另运行部分写入样例。

本程序使用目标路径所在文件系统。C++ 聚合层的接入位置见接口对照简表。

[开发包](<../../README.md>) · [函数索引](<../../第一版代码目录与函数索引.md>)
