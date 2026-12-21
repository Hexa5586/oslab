# 完整课程运行资源

生产器将全部实验的对象、教学输入和生产MiniFS组合为同一份固定资源。[artifacts/link.json](artifacts/link.json)记录三个内核工程的对象、ramdisk与输入目录；构建器始终装入全部内容，judge筛选不改变这些资源。

正常课程包已提供成品。维护者修改输入后从课程根目录执行 `make assets`。逻辑输入名lab/group/inputs/...保持稳定；实际磁盘路径由中央登记及清单解析，不拼接旧目录或按实验选择内存布局。
