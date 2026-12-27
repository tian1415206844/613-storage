# 文件服务

[file_service.hpp](file_service.hpp) 提供 R02 search 和 R01 fetch。

search 只在调用身份可见的文件名中做包含匹配。fetch 委托 Files::read，再次检查权限和布局版本。

实际网络协议、预览、处理任务和后端注册按接口分组另行接入。

[开发包](<../README.md>) · [函数索引](<../第一版代码目录与函数索引.md>)
