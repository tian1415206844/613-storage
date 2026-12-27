# 采集端

[recorder.hpp](recorder.hpp) 中的 Recorder 代表一个按顺序向文件尾部追加内容的记录器。

stage 暂存请求号和数据。flush 调用 Files::append。确认后推进写入位置并释放缓存。异常时保留本批数据，occupied 可查询是否仍占用。

T06 检查缓冲区，M02 至 M06 检查重开后的原号重试。跨进程重试仍需采集端提供原数据。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
