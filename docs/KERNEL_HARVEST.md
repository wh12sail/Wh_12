<!--
CausalNode - Rule-based inference kernel
Copyright (C) 2026 wh12sail <wh_12_sail@outlook.com>
SPDX-License-Identifier: GPL-3.0-or-later
Version: 0.01.0

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

------------------------------------------------------------------
中文说明：本文件是 CausalNode 规则推演内核的一部分，采用 GPLv3 授权。
上述英文声明为具有法律效力的正式文本，本段中文仅为便利阅读，
如与英文原文存在歧义，以英文原文为准。
------------------------------------------------------------------
-->

# 真实内核收割报告（第五步）

对象：`linux-7.3/`（Linux 7.3 "Baby Opossum Posse"）
规模：fs / mm / kernel / drivers / net 五个顶层目录，各取 25 个 `.c`，共 **125 个文件、2614 个函数**
产出：`kernel_harvest_training.txt`（1264 行，131 例）、`evidence/harvest_index.tsv`（132 行证据）、`aic_harvest`（860 行 C）

---

## 0. 先纠正一个前提

**这个项目里原先没有 `kernel_harvester`。** `grep -r harvest` 全工程零命中；第二轮那 18 条"内核公理"是我从 `init/main.c`、`Makefile` 手工抄的，不是程序抽的。

所以这轮第一件事是把它造出来：`harvest.c` → `aic_harvest`。它是行扫描器，不做语法树、不做语义理解，只认它能证明的几种 C 形态。**识别不出来就丢弃**，不猜。

## 1. 证据链：一条事实一个序号

符号形如 `kcalloc#4`，`#` 后是全局序号，在 `evidence/harvest_index.tsv` 里对应唯一一行：相对源码根的路径 + 行号 + 所在函数。

```
4  alloc  kcalloc#4  .../fs/omfs/inode.c  351  omfs_get_imap  有非空检查
14 lock   d_lock#14  .../fs/dcache.c     1048  d_make_discardable  同函数内未见解锁
```

**为什么不用文件名做身份**：`fs/inode.c`、`fs/ext4/inode.c`、`fs/xfs/inode.c` 都叫 `inode.c`。用 basename 当符号会把三个不同站点的证据混成一个——那是编造。序号保证"一条事实一个站点"。

## 2. C 形态 → 谓词 → 类型

| 源码形态 | 事实 | 论元类型（来自语法，不来自词义） |
|---|---|---|
| `char *buf = kmalloc(...)` | `kmalloc#7 分配出 buf#7` | 调用点=操作，返回值=指针 |
| `if (!buf)` / `if (WARN_ON(!buf))` / `if ((buf = kzalloc(...)) == NULL)` | `kmalloc#7 执行 非空检查` | 操作 |
| `buf->f` / `buf[i]` | `buf#7 被 解引用` | 指针 |
| `out: kfree(buf)` | `kfree#7 释放 buf#7` | 操作 / 指针 |
| `mutex_lock(&sbi->lock)` | `mutex_lock#9 加锁于 sbi_lock#9` | 操作 / 锁 |

`锁 ⊂ 指针`、`错误码 ⊂ 数值` 这两条子类型是真实的：C 里锁就是句柄/地址。所以 `R_K_LOCK_PAIR` 的 Y 在格上合并成**锁**（前提要求锁、结论要求指针 → 取窄者），而不是泛指针。

## 3. 收割结果

| 项 | 数 |
|---|---|
| 文件 / 函数 | 125 / 2614 |
| 分配站点 | 43（**43 有非空检查，0 无**） |
| 锁站点 | 60（58 配对，2 同函数内未见解锁） |
| 释放站点 | 27 |
| 训练案例 | 131 |
| 超长函数跳过 | 0 |

**分配这一项是 0 脏数据。** Linux 源码在这条法则上极其守纪律（`checkpatch` 也盯这个），我扫了 43 处，一处漏校验都没有。这个 0 是真结论，不是我挑出来的。

## 4. 沉淀出的四条法则

| 规则 | 前提 | 结论 | 变量类型 | 真实支持 |
|---|---|---|---|---|
| `R_K_ALLOC_CHECK` | `X 分配出 Y` ∧ `X 执行 非空检查` | `Y 满足 非空校验` | X:操作 Y:指针 | 43/43，反例 0 |
| `R_K_LOCK_PAIR` | `X 加锁于 Y` ∧ `Z 解锁于 Y` | `Y 满足 配对` | X:操作 Y:**锁** Z:操作 | 58 配对；2 证据不足 |
| `R_K_FREE` | `X 分配出 Y` ∧ `Z 释放 Y` | `Y 满足 无泄漏` | X:操作 Y:指针 Z:操作 | 27 |
| `R_K_MEM_SAFE` | `X 满足 非空校验` ∧ `X 满足 无泄漏` | `X 可 安全解引用` | X:指针 | 由前两条链式合出 |

`R_K_MEM_SAFE` 不是从数据里直接读到的，是**推出来的**：给一个站点「分配出 + 执行非空检查 + 释放」三件事，引擎分三步自己走出 `安全解引用`。这是当前最硬核的一条，也是这次归档的对象。

## 5. 拦截统计（三条线，分开算）

| 线 | 数量 | 说明 |
|---|---|---|
| 真实数据上的类型拒绝 | **0** | 收割器按语法形态定型，本身不产脏事实；这是好事，不是检查失效 |
| 注入探针 | **6/6 拒绝** | 动物→操作、函数名→操作、指针→操作、锁→操作、指针→锁；第 7 条合法事实照常推理 |
| 自举候选被类型判死 | **810** | 归纳器只会拼三元组，不懂论元角色；这些候选在第三步之前会直接进冷记忆 |
| 门禁（前提冲突）拦截 | 0 | 真实数据上没有"同前提反结论"的规则，如实记 0 |

注入探针的六条理由（程序原样输出）：

```
谓词「分配出」的主语要求操作，而「汤姆」是动物
谓词「分配出」的主语要求操作，而「kmalloc」是函数
谓词「执行」的主语要求操作，而「裸指针」是指针
谓词「加锁于」的主语要求操作，而「kmalloc」是函数
谓词「加锁于」的主语要求操作，而「可疑锁」是锁
谓词「加锁于」的主语要求操作，而「裸指针」是指针
```

反例探针 `kernel_probe_refute.txt`：故意加载一条过度概括的「加锁即配对」，拿两个真实站点（`dcache.c:1048`、`dcache.c:2971`）各砍一刀，`剩余证据 100→25→0，规则停用`，第四个构造站点起不再预测。**这两个站点不是"违规代码"，是"证据不足"**——解锁可能在 `finish_dput()` 里，行扫描看不见。它们只够证伪那条过度概括，不够断言内核有死锁。

## 6. 收割器自己踩过的三个坑（都是"编造事实"级别的）

1. `char *buf, *p = ERR_PTR(-ENOMEM);` —— 声明里的 `*buf` 被当成解引用。行扫描无法可靠区分声明与解引用，**所以 `*p` 一律不算解引用，只认 `p->` 和 `p[`**。宁可漏收割。
2. `sbi->s_imap = kcalloc(...)` —— 左值只截到 `imap`，于是 `if (!sbi->s_imap)` 永远找不到，好代码被判成脏片段。改成支持 `a->b` 成员链。
3. `if ((skb = alloc_skb(...)) == NULL)` —— 校验写在赋值表达式里，是内核最常见写法。判据：语句以 `if` 开头且到赋值号为止括号未闭合。

这三处都是先"报出了脏数据"，再人工核对源码，发现是收割器错而不是代码错。**报告里每一个 0 都是这么核对出来的。**

## 7. 局限（写清楚，不含糊）

- **"有校验"是乐观的**：函数级扫描，不看位置、不看分支可达性。校验写在解引用之后也算"有"。所以"0 未校验"可信（整个函数里真没出现过检查），"已校验"可能是虚高。
- **跨函数看不见**：解锁/释放在被调函数里，行扫描一律记"未见解锁"，不作断言。
- **锁站点抽样 60 个**：索引层没做（你要求等内核喂进来再上哈希索引），全量 661 个站点会让推理退化成 O(n²)。抽样按文件遍历顺序取，不是随机。
- **不判路径可达性**：只判"同函数内有没有这个操作"，不判每条 return 路径。
- **810 条自举候选全灭**说明归纳器本身要修：它拼链时不看论元角色。类型系统挡住了它，但挡住不等于修好。

## 8. 归档与文言压缩

最硬核的一条 `R_K_ALLOC_CHECK`（43/43 支持）连同另外三条一起做成法则档案，逐条文言压缩：

```
R_K_ALLOC_CHECK  135 B → 102 B  调用点分配出指针且执行非空检查，则该指针满足非空校验；「曲突徙薪」。
R_K_LOCK_PAIR    141 B → 105 B  调用点加锁于某锁且另一调用点解锁于该锁，则该锁满足配对；「如履薄冰」。
R_K_FREE          90 B →  90 B  （无字典命中，原样保留）
R_K_MEM_SAFE     123 B → 123 B  （无字典命中，原样保留）
合计             489 B → 420 B  省 14%
```

字典补了三条（都有典籍出处）：`曲突徙薪`《汉书·霍光传》、`厝火积薪》同篇、`如履薄冰》`《诗经·小雅》。**只有已知因果串才会被替换**，所以覆盖率取决于字典，14% 是真实数字，不美化。

回读验证：`./aic_seed roundtrip` → `逐字节一致（原始135字节 → 压缩102字节）`。

两层归档：

```
第1层 归档库   data/session_archive.tar      112,640 B
第2层 压缩库   data/session_archive.tar.xz     5,280 B   （xz 压缩 95.3%）
→ cold_repo/archive/kernel_laws.tar.xz        （提交 f510f33）
```

归档内容含 1400+ 行温记忆分片与 `[LAW]` 法则档案，流式解压可逐行读回。

## 9. 全量回归

```
isa 5 · compile_axiom 11 · assembly 21 · kernel_bootstrap 18 · multilang 16
bootstrap_meta 6 · rigor 15 · type 8 · kernel_harvest 131        共 231 例
判定不符 = 0（九套全过）
```

仓库：465 提交 / 80 条规则文件 / 4 条内核法则带签名落盘。

## 10. 复现

```sh
make                                              # aic_seed + aic_harvest
./aic_harvest --dir linux-7.3/fs \
              --dir .../mm --dir .../kernel --dir .../drivers --dir .../net \
              --max-files 25 --max-lock 60 \
              -o kernel_harvest_training.txt -i evidence/harvest_index.tsv
sh train_all.sh                                   # 九套 231 例
./aic_seed train kernel_probe_type.txt            # 类型注入探针：6/6 拒绝
./aic_seed train kernel_probe_refute.txt          # 反例探针：100→25→0 停用
```
