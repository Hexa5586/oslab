# MiniFS 选做用例

每项各用一份镜像副本。普通槽容量为 4096 字节。除 DIR-04 的空目录外，开始时都有以下五个槽。

| 槽号 | 名称 | 内容 | 容量（字节） |
| --- | --- | --- | --- |
| 0 | `seed` | `abc` | 8192 |
| 1 | 空闲 | — | 4096 |
| 2 | `0123456789abcdef` 连写三遍 | 空文件 | 4096 |
| 3 | `Notes` | `Hi` | 4096 |
| 4 | 空闲 | — | 4096 |

查询和遍历成功取得文件时，核对完整的 56 字节记录和两侧的标记。记录含两个 32 位长度和 48 字节名称区。调用失败或遍历结束时，输出区保留原样。每项都要正常退出、回收任务、卸载镜像。除 RENAME-01 对名称和名称长度的变更外，所有镜像字节应保持不变。

## `stat.info` · STAT-01　短名与 48 字节名

查询 seed 和长名空文件，检查实际长度、完整名称和未用字节。两次都应返回 0，分别给出 3 和 0 字节的文件长度。短名尾部为零，记录两侧的标记不变。

`oslab_judge_lab_9_case_stat_info_testcase()`

## `stat.errors` · STAT-02　查询失败不写输出

依次试大小写不同的名称、非法名称和不可用的地址，失败时输出区不变。查询 `Seed` 得 `-2`，`.bad` 和空名得 `-22`，49 字节名得 `-36`，空名称指针得 `-14`。查询 `seed` 时只剩 8 个可写字节，应返回 `-14`，保留全部 8 个字节。把输出地址设在 `UINT64_MAX-3`，查 `seed` 时地址加 56 溢出，得 `-75`，查 `lost` 时直接得 `-2`。卸载后再查 `seed` 得 `-2`。

`oslab_judge_lab_9_case_stat_errors_testcase()`

## `dir.first` · DIR-01　从第一个槽开始

从游标 0 取得 seed，返回 1，文件长度为 3。名字后面剩余的 44 个字节全为零。

`oslab_judge_lab_9_case_dir_first_testcase()`

## `dir.holes` · DIR-02　跳过空槽后继续

从游标 1 跳过空槽，读到长名空文件，再用返回值继续找到 Notes。两轮分别返回 3 和 4，文件长度分别为 0 和 2。

`oslab_judge_lab_9_case_dir_holes_testcase()`

## `dir.end` · DIR-03　末尾和越界游标

5 个槽中最后一槽为空。游标 4 和 5 返回 0，6 和 UINT64_MAX 返回 -22。四次调用都应保留原输出区。

`oslab_judge_lab_9_case_dir_end_testcase()`

## `dir.empty` · DIR-04　空目录与未挂载

从游标 0 读空目录返回 0，卸载后再读返回 -2，两次均不写输出。这一项使用同样有 5 个槽、但一个文件也没有的镜像。

`oslab_judge_lab_9_case_dir_empty_testcase()`

## `dir.output` · DIR-05　无法写完整记录

给空地址和仅剩 8 字节的输出区，均返回 -14，前 8 字节不变。两次游标都为 0，目录里有 `seed`。再传入 `UINT64_MAX-3` 作为输出地址，游标 0 应得到 `-75`，游标 5 已到末尾，不检查输出地址，返回 0。

`oslab_judge_lab_9_case_dir_output_testcase()`

## `rename.in-place` · RENAME-01　原槽改名

把 seed 改为 x，旧名失效，新名读到 abc，槽号、容量及内容不变。第一次返回 0。再用基础读文件调用查旧名得到 `-2`，读 `x` 返回 3。第 0 号槽的名称长度变为 1，名称为 `x` 加 47 个零字节。

`oslab_judge_lab_9_case_rename_in_place_testcase()`

## `rename.same` · RENAME-02　改为原名

把已有文件改为原名成功。不存在的文件即使两名相同也返回 -2。先用 `seed`，再用 `lost`。

`oslab_judge_lab_9_case_rename_same_testcase()`

## `rename.conflict` · RENAME-03　目标重名与源文件缺失

试着把 seed 改成已有的 Notes，再试缺失的源文件，原目录和内容不变。第一次应返回 `-17`，把 `lost` 改为 `x` 应返回 `-2`。

`oslab_judge_lab_9_case_rename_conflict_testcase()`

## `rename.names` · RENAME-04　先检查两个名称

分别给原名和新名传入非法长度、字符和地址。源文件不存在时也先检查新名。空名、49 字节、非法字符、空地址分别得到 `-22`、`-36`、`-22`、`-14`。其中把 `lost` 改为 `a/b`，应先报告新名非法。卸载后将 `seed` 改为 `x`，应得到 `-2`。

`oslab_judge_lab_9_case_rename_names_testcase()`
