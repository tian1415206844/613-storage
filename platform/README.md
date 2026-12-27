# 设备直传接口

[transport.hpp](transport.hpp) 声明 P01 submit 和 P02 query、stop。

参数见 [Transfer 和 Completion](../interfaces/extensions.hpp)。文件确认说明数据可以对外发布，设备停止说明缓冲区可以被重新使用的一个必要条件已满足。

当前只有接口声明。设备控制由平台接入。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
