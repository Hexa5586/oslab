# 在 Ubuntu 里看 MiniFS

实验九里，我们从 64 字节的文件项里读出了 `cat` 的长度和起点。想核对自己的计算，先在课程根目录打开终端。

```sh
python3 -B -m tools.minifs.view --course table
```

`--course` 会打开[构建内核时链接的镜像](../../labs/support/course-resources/artifacts/ramdisk.img)，按[课程清单](manifests/base-production.toml)逐槽检查。第 2 号槽从偏移 208896 开始，给 `cat` 留了 102400 字节。读 ELF 时只取“长度”那一列的字节数。第 4 至 7 号和第 22 至 26 号槽还空着，所以没有文件名，长度栏显示 `-`。

还可以只看一个文件，或检查整张镜像。

```sh
python3 -B -m tools.minifs.view --course stat cat
python3 -B -m tools.minifs.fsck --course
```

检查通过时会看到 `MINIFS_FSCK_OK files=18 entries=27 bytes=37195776`。内核启动后，`editor` 写的是 QEMU 内存里的副本。即使刚用它保存了 `notes`，Ubuntu 这里仍然数到 18 个文件。

## 做一张同时有空文件和空槽的小镜像

下面的命令在课程根目录执行。先建一个临时目录，并把它的路径保存在当前终端的变量 `work` 里。`seed` 有三个字节，`empty` 是个空文件。

```sh
work=$(mktemp -d)
printf abc > "$work/seed"
touch "$work/empty"
cat > "$work/inputs.toml" <<'END'
schema_version = 1
format = "oslab.minifs.mkfs-input.v2"
entry_count = 3
slot_size = 4096
slot_sizes = [4096, 8192, 4096]

[[files]]
name = "seed"
source = "seed"
slot = 0

[[files]]
name = "empty"
source = "empty"
slot = 2
END
```

`source` 相对于清单所在的目录。`slot` 指定放在哪个槽，省略时按清单里的次序从 0 编号。所有槽等大时可以省掉 `slot_sizes`，这时每个槽的容量都等于 `slot_size`。

```sh
image="$work/image.img"
python3 -B -m tools.minifs.mkfs --manifest "$work/inputs.toml" --output "$image"
python3 -B -m tools.minifs.view --image "$image" \
    --entry-count 3 --slot-size 4096 --slot-sizes 4096,8192,4096 table
```

看看后两行。第 2 号槽有名字、长度为 0。第 1 号槽空闲，容量却是 8192。按[实验九的规则](../../docs/spec.pdf)，现在想再创建一个普通文件，应该成功吗？

把上一条命令末尾的 `table` 换成 `list`，就能取得 JSON 格式的文件目录。换成 `extract seed --output "$work/copy"` 可以把 `seed` 提取到一个新文件里。若目标已存在，命令会报错并保留原文件。要检查镜像，给 `fsck` 同样的容量参数。

```sh
python3 -B -m tools.minifs.fsck --image "$image" \
    --entry-count 3 --slot-size 4096 --slot-sizes 4096,8192,4096
```

## 重新制作课程镜像

课程包里已有成品。需要试编用户程序时，可以在课程根目录另做一份。

```sh
python3 -B -m tools.minifs.build_base_ramdisk --output build/base-ramdisk
```

这条命令使用课程的 RV64 工具链编译各用户程序。可以沿着 `table` 打印的偏移逐项核对。

| 槽号 | 初始内容 | 每槽容量 |
| --- | --- | ---: |
| 0 至 3 | `shell`、`editor`、`cat`、`rm` | 102400 字节 |
| 4 至 7 | 空闲 | 102400 字节 |
| 8 | `mgba` | 1 MiB |
| 9 | `pokemon.gba` | 32 MiB |
| 10 | `pokemon.sav`，初始各字节均为 `0xff` | 128 KiB |
| 11 至 21 | [从 echo 到 mv 的 11 个命令](../../user/README.md) | 102400 字节 |
| 22 至 26 | 空闲 | 102400 字节 |

目录共有 27 项，仍在前 4096 字节内。第 11 号槽起点为 35557376。构建器只读压缩的游戏文件，输出 `build/base-ramdisk/ramdisk.img`。此时 `--course` 看的还是原来的镜像。

维护仓库中的 `make assets` 会重新生成镜像和各实验输入，供下次构建内核时链接。自动测试用的小型课程 ROM 有单独的测试镜像。
