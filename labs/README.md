# 运行公开用例

第一次运行测试在[指导书的实验一](../docs/lab-manual.pdf)，菜单里选实验一。先完成串口的三个函数，把调用写进自己的 `oslab_main`。
例如要测六项串口行为，C 用 `oslab_judge_lab_1_testcase();`，Rust 用
`unsafe { lab_api::oslab_judge_lab_1_testcase() };`。后面可以继续执行自己的代码，
也可以按指导书调用固件关机。其他实验的前置条件和调用方式见[任务书](../docs/lab-requirements.pdf)。

在 `kernel/c-kernel` 或 `kernel/rust-kernel` 里执行

```sh
make build && make judge
```

1. 按 → 展开 `all`，再按 ↓ 移到实验一。回车选择整个实验。
2. 只想看一个用例，在实验一上按 →，选中用例再回车。← 收起或回到父行。Esc 取消，此时还没启动 QEMU。
3. 等内核关机。串口的六项都通过时，报告有 `PASS 6`、`记录 6/6`。
   如果只选了 `uart.tx.single`，报告只计算这一项。其余五项仍会执行。

到了实验四，展开实验名，在“物理页 4 项”上回车，就能看分配器的四项结果。
要单看跨页复制，再运行一次，依次展开实验四、`Sv39` 和 `SV39-06`，选 `main`。
这一项还要等到实验七才有两条 `abi` 记录。只选 `main` 时，先看这一条是否通过。

测试由内核调用。选中了用例却没有调用它，会看到 `NOT_RUN`。有些用例要分别跑 C、Rust 用户程序，
两个版本都符合预期，这个用例才算通过。无论内核用哪种语言，检查方法相同。检查记录由课程库写出，自己的内核照常提供任务书里的接口。

## 运行记录

`make run` 和 `make judge` 用同一份已有的 ELF、设备和输入。改完源码要重新构建。
两条命令都把串口字节完整保存到本次 `build/launch-*/uart.log`。
交互终端里的 `make judge` 显示普通输出、用例进度和测试结果，收起 JSON、长字节串和应用自动操作时的画面。
要逐字查看，用 `make judge V=1`。输入或输出接到管道时，默认评判全部用例，原始串口照常输出。

`[JUDGE]` 开头的汇总来自宿主。若出现 `FAIL`，先找用例名下方的第一处差异。
例如 `uart.tx.long` 期望 10,496 字节，偏移 1 就收到 B，说明第二个字节已经不对。
`records.jsonl` 逐条保存判定，`summary.json` 记录本次选择、实际执行和最终结果。
同一项反复调用，早先的失败也保留。看见阶段汇总后如果进入 shell，仍可操作，输入 `exit` 正常结束。

课程共有 27 组、160 个用例。基础部分包括 120 个基础功能用例和 11 个组件自检，
另有实验九的 11 个和实验十二的 18 个选做用例。完整运行需 212 条记录，不同阶段和语言变体仍属于同一个用例。
选 `all` 时，选做项缺失或失败会单独列出，不影响基础部分。只选实验九的选做组或只选实验十二时，结果按所选项目计算。

`make run` 没有自动结束期限。判题时，默认等待下一项 180 秒，已开始的项目按组内时限判断。
所选基础项都有了结果，普通 shell 可以一直等待命令。维护者可用 `--timeout N` 另设整次运行秒数，0 表示不另设期限。

## 做到哪一步，可以先试什么

指导书和任务书的实验号与菜单一致。实验零启动和实验三的时钟练习只需 `make run`。
能在 S 态数到 3，就可以做实验四，给第一个用户程序准备页表，随后再验实验三的六个用例。

| 实验与菜单 | 可以先试什么 | 各组有几项 |
| --- | --- | --- |
| [实验一　串口](lab1-uart/README.md) | 发一个 A | 收发 6 |
| [实验二　工程基础](lab2-foundations/README.md) | 传 7 和 9 给同一个函数 | [调用和内核堆](lab2-foundations/interfaces/README.md) 8、[平台](lab2-foundations/platform/README.md) 3 |
| [实验三　陷阱](lab3-traps/README.md) | 执行用户程序，分别观察退出和异常 | 用户异常与中断 6 |
| [实验四　内存](lab4-memory/README.md) | 先验物理页与复制。用户程序能返回后验 Sv39，到实验七补齐两条输入记录 | [物理页](lab4-memory/physical-pages/README.md) 4、[Sv39](lab4-memory/sv39/README.md) 6 |
| [实验五　ELF](lab5-elf/README.md) | 不给 `cat` 传文件名，看它以 2 退出 | [装载](lab5-elf/loader/README.md) 15、[回收](lab5-elf/recovery/README.md) 4 |
| [实验六　用户堆](lab6-user-heap/README.md) | 让堆尾越过页边界一个字节 | `brk` 5 |
| [实验七　调度](lab7-scheduler/README.md) | 让两个任务交替输出，再让其中一个睡一会儿 | 轮转、等待与回收 7 |
| [实验八　消息队列](lab8-message-queue/README.md) | 先试同一个任务发两条、收两条 | 收发与阻塞唤醒 6 |
| [实验九　MiniFS](lab9-minifs/README.md) | 从镜像里找到 `cat` | [挂载](lab9-minifs/mount/README.md) 26、[文件操作](lab9-minifs/minifs/README.md) 8、[Rust 文件库](lab9-minifs/minifs-interop/README.md) 1、[选做](lab9-minifs/extensions/README.md) 11 |
| [实验十　应用启动](lab10-spawn/README.md) | 输入 `cat notes` | [应用入口](lab10-spawn/app-abi/README.md) 2、[完成通知](lab10-spawn/completion/README.md) 2、[创建](lab10-spawn/spawn/README.md) 6 |
| [实验十一　综合应用](lab11-integration/README.md) | 编辑一个文件，再把文件名当成程序名 | [出错后重试](lab11-integration/shell-recovery/README.md) 4、[编辑](lab11-integration/shell-file/README.md) 1、[并发](lab11-integration/concurrency/README.md) 1、[回收](lab11-integration/lifecycle/README.md) 5、[重复启动](lab11-integration/soak/README.md) 5 |
| [实验十二　图形与输入](lab12-graphics/README.md)（选做） | 只交一个像素 | [DMA](lab12-graphics/dma/README.md) 2、[参数](lab12-graphics/frame-boundaries/README.md) 8、[图像和按键](lab12-graphics/graphics-workloads/README.md) 7、[mGBA](lab12-graphics/mgba/README.md) 1 |

想自己运行表里的小程序，见[教学示例](support/teaching/README.md)。
每项验收如何准备输入、怎样调用、检查哪些结果，见[任务书](../docs/lab-requirements.pdf)。
查函数签名时，C 看 [judge.h](../kernel/c-kernel/include/oslab/judge.h)，
Rust 看 [lab_api.rs](../kernel/rust-kernel/lib/lab_api.rs)。

## 公开源码和输入

实验一的发送用例在两条记录之间只调用同学写的 `put` 和 `flush`。
宿主比较中间的全部字节。窗口结束后，诊断信息会继续从串口发出。
即使字节全对，也不能据此判断 `flush` 返回的那一刻发送器是否已空。
用户态程序的输出仍经过自己实现的 `write`。

测试代码、断言和判定算法都随包提供。只有发送辅助信息的底层代码以各工程中的
`lib/judge/diagnostic-uart.o` 分发。它不读输入，不检查结果。课程包已备好测试和教学程序，
同学无需重编。要了解各项判定能说明什么，见[功能规范](../docs/spec.pdf)。

## 维护和扩展

每组的源程序、检查和断言放在对应的实验目录里。构建产物在各自的 `artifacts/`，
包含已编译的对象、用户 ELF、镜像和资源说明。
[link.json](support/course-resources/artifacts/link.json) 列出两套框架要装入的全部资源。
[宿主判定程序](support/judge/host/) 从 [catalog.toml](catalog.toml) 读出预期结果和精确分值。

在维护仓库根目录执行 `make assets`，可以重新构建各组对象、用户 ELF、MiniFS 镜像、ROM 和声明。
它会重建所有固定输入。课程包里的 `labs/build.py` 也能从现有源码重新构建，无需 Git。

增加用例时，把调用和断言放在相应模块，把用例编号、入口、阶段、变体、检查、预期结果和分值写进
[catalog.toml](catalog.toml)。维护者还要同步接口声明、三册正文和预编译输入。
通用判定器统一处理记录、串口、截图和进程状态，组内无需另写启动脚本。
