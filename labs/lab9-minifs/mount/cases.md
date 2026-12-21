# 挂载、换根和卸载

先用一张有 8 个槽、每槽 102400 字节的镜像。里面有 `seed` 和 `workload.elf` 两个文件。只在内核里挂载和查找，无需执行其中的程序。

整组调用 `oslab_judge_lab_9_group_mount_testcase()`。

## `replace-root · MINIFS-ROOT-01`　同名文件在新根里内容不同

先挂一张合法镜像，读到 `seed=abc`。不卸载，直接挂载一张从奇数地址开始的镜像。三个槽的容量依次为 8192、4096、12288 字节，最后一个槽里的 `seed` 应为 `xyz`。查找 `workload.elf` 应返回 `-2`，地址和长度都清零。新镜像字节不变，两次挂载和最后的卸载都返回 0。卸载后再查 `seed`，应返回 `-2`，指针和长度都清零。

- `oslab_judge_lab_9_case_replace_root_testcase()`

## 损坏的镜像不能替换旧根

下列 25 项各改动一处，偏移都从镜像第 0 字节算起。每项先挂载合法镜像，读到 `seed=abc`。按实际长度挂上修改后的镜像时，必须返回 `-22`。传入的镜像一字节也不能改，旧根仍能读到 `abc`。卸载后重挂原镜像，仍能读到 `abc`，最后卸载。

## `bad-magic · MINIFS-IMAGE-01`　开头的标识不对

偏移 0 的第一个字节改成 0。

- `oslab_judge_lab_9_case_bad_magic_testcase()`

## `bad-version · MINIFS-IMAGE-02`　未知版本

把偏移 8 的版本从 2 改为 3。

- `oslab_judge_lab_9_case_bad_version_testcase()`

## `bad-header-size · MINIFS-IMAGE-03`　头长度错误

偏移 10 改成 0，头长度不再是 64。

- `oslab_judge_lab_9_case_bad_header_size_testcase()`

## `bad-entry-size · MINIFS-IMAGE-04`　项长度错误

偏移 12 改成 0，目录项长度不再是 64。

- `oslab_judge_lab_9_case_bad_entry_size_testcase()`

## `bad-name-width · MINIFS-IMAGE-05`　名字字段宽度错误

偏移 14 改成 0，名字字段宽度不再是 48。

- `oslab_judge_lab_9_case_bad_name_width_testcase()`

## `bad-entry-count · MINIFS-IMAGE-06`　项数为零

将偏移 16 处的 32 位目录项数改为 0。

- `oslab_judge_lab_9_case_bad_entry_count_testcase()`

## `bad-slot-size · MINIFS-IMAGE-07`　普通槽没有按页对齐

将偏移 20 处的 32 位容量改为 4097。4096 是合法值，不能要求所有镜像都用 102400。

- `oslab_judge_lab_9_case_bad_slot_size_testcase()`

## `bad-table-offset · MINIFS-IMAGE-08`　目录表起点错误

把偏移 24 的字节改为 1，使表起点偏离头尾。

- `oslab_judge_lab_9_case_bad_table_offset_testcase()`

## `bad-data-offset · MINIFS-IMAGE-09`　数据区起点错误

将偏移 33 的字节清零。记录的数据区起点与目录表末尾向上按页对齐的结果不符。

- `oslab_judge_lab_9_case_bad_data_offset_testcase()`

## `bad-image-size · MINIFS-IMAGE-10`　头中声明的总长度错误

把偏移 40 的字节改为 1，声明总长度与实际大小不一致。

- `oslab_judge_lab_9_case_bad_image_size_testcase()`

## `bad-flags · MINIFS-IMAGE-11`　出现未定义的标志

把偏移 48 的字节改为 1。

- `oslab_judge_lab_9_case_bad_flags_testcase()`

## `header-reserved · MINIFS-IMAGE-12`　第一处头保留字段非零

把偏移 52 的字节改为 1。

- `oslab_judge_lab_9_case_header_reserved_testcase()`

## `header-reserved1 · MINIFS-IMAGE-13`　第二处头保留字段非零

把偏移 56 的字节改为 1。

- `oslab_judge_lab_9_case_header_reserved1_testcase()`

## 从第一项查到最后一个槽

从偏移 64 开始是目录项。下列各项沿用前面的挂载步骤，每张坏镜像都应返回 `-22`，输入不变，旧根仍可用。

## `entry-state · MINIFS-IMAGE-14`　出现第三种目录项状态

偏移 64 改为 2。只允许 0 表示空闲、1 表示已用。

- `oslab_judge_lab_9_case_entry_state_testcase()`

## `entry-name-length · MINIFS-IMAGE-15`　占用的目录项没有名字

把偏移 65 的名称长度清零。

- `oslab_judge_lab_9_case_entry_name_length_testcase()`

## `entry-reserved · MINIFS-IMAGE-16`　目录项保留字节非零

把偏移 66 的字节改为 1。

- `oslab_judge_lab_9_case_entry_reserved_testcase()`

## `file-too-large · MINIFS-IMAGE-17`　实际文件比槽多出一个字节

把偏移 68 的 32 位文件长度改为 102401，槽仍只有 102400 字节。

- `oslab_judge_lab_9_case_file_too_large_testcase()`

## `invalid-name-byte · MINIFS-IMAGE-18`　名字里出现路径分隔符

偏移 72 的首个名称字节改为斜线 `/`。

- `oslab_judge_lab_9_case_invalid_name_byte_testcase()`

## `name-tail · MINIFS-IMAGE-19`　短名字之后还有非零字节

偏移 76 紧接在 `seed` 后面。把该字节改为 1，名字长度仍为 4。

- `oslab_judge_lab_9_case_name_tail_testcase()`

## `entry-reserved1 · MINIFS-IMAGE-20`　槽偏移错误

将偏移 120 的字节改为 1，槽偏移不再按页对齐。这四字节记录偏移，后四字节记录容量。

- `oslab_judge_lab_9_case_entry_reserved1_testcase()`

## `free-entry-nonzero · MINIFS-IMAGE-21`　空闲项还留着文件信息

把偏移 200 的字节改为 1。空闲项前 56 字节应全是零。

- `oslab_judge_lab_9_case_free_entry_nonzero_testcase()`

## `alignment-padding · MINIFS-IMAGE-22`　目录与数据之间的填充非零

把偏移 576 的第一个填充字节改为 1。

- `oslab_judge_lab_9_case_alignment_padding_testcase()`

## `duplicate-name · MINIFS-IMAGE-23`　两个文件同名

把偏移 64 处的前 56 字节复制到偏移 128。第二项仍保留自己的槽位置和容量，但名字也成了 `seed`。

- `oslab_judge_lab_9_case_duplicate_name_testcase()`

## `truncated-image · MINIFS-IMAGE-24`　实际镜像少一个字节

从末尾截去 1 字节，最后一个槽不再完整。

- `oslab_judge_lab_9_case_truncated_image_testcase()`

## `trailing-image · MINIFS-IMAGE-25`　实际镜像多一个字节

在最后一个槽后追加 1 字节，即使追加的是零也应拒绝。

- `oslab_judge_lab_9_case_trailing_image_testcase()`
