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

# 使用手册

面向"我要真的用它做点事"的人。规格与设计理由见 [SPEC.md](SPEC.md)，这里只讲怎么用。

---

## 0. 前置

```bash
gcc --version      # 需要 gcc
git --version      # 可选：装了才有冷记忆的版本历史
```

只有这两个外部依赖。没有 pip、npm、cmake。

```bash
cd <仓库目录>
sh build.sh        # 编译，并跑一遍内置演示
```

`build.sh` 不需要执行权限（用 `sh` 调），也不会碰你的系统目录。

---

## 1. 教它第一条规则

案例文件是纯文本，`key=value`，空行或 `CASE=` 分隔，# 开头是注释。最小可用案例：

```
CASE=P001
TYPE=positive
DECL=文件A:file
DECL=文件B:file
SIG=同源:file>file
FACT=文件A|哈希一致|文件B
FACT=文件A|实体一致|文件B
EXPECT=文件A|同源|文件B
INFER=1
RULE_PREMISE=X|哈希一致|Y
RULE_PREMISE=X|实体一致|Y
RULE_CONCLUSION=X|同源|Y
```

```bash
./aic_seed train my_cases.txt
```

输出里看三件事：

- `案例=N 判定不符=0` —— 全部按预期判定
- `规则=N(生效M)` —— 规则总数与其中未被门禁判死的
- `错误案例=` / `冲突=` —— 反向纠错与规则冲突的数量

`判定不符` 不是"程序崩了"，是**它的判断和你的预期不一致**。这时候要看的不是代码，是那条规则：要么你教错了，要么规则库里有条更一般的法则在压它。

字段全表（`TYPE`、`FACT`、`INFER`、`FIX_RULE`、`RULE_POLARITY`、`REFUTE`、`GENERALIZE` 等）见 `train.c` 顶部注释，示例见 `train_cases.example.txt`。

---

## 2. 教它一个全新领域

顺序照抄，别跳：

1. **声明类型和谓词签名**。`DECL=猫:animal`、`SIG=位于:file>host`。类型名可以写中文。
2. **先给正向案例**（`TYPE=positive`），让它把规则立起来。
3. **再给反向案例**（`TYPE=negative`），用 `FIX_RULE=` 指定要固化的修正规则，让它知道"这么推是错的"。
4. **最后跑一次全量回归**：`sh train_all.sh`，确认新领域没把旧判断顶翻。

反向案例的四字段 `REASON/FLAW/FIX/CHAIN` 是必填的。它们的用处不是给人看的备注——固化时会写进冷记忆，成为"这条规则为什么存在"的证据。

新领域建议单独一个文件，并在 `train_all.sh` 里加一行 `run my_cases.txt`，这样以后每次回归都会带上它。

---

## 3. 直接问它

```bash
./aic_seed say "文件A|哈希一致|文件B"
```

投喂事实，它会把能推出的结论连推理链一起打出来。推不出来时会明说"暂未触发新结论，种子保持沉默"——这是设计，不是故障。

```bash
./aic_seed explain "文件A|同源|文件B"
```

反查：这条结论凭什么成立，用到哪几条规则、哪几条事实。

```bash
./aic_seed report
```

让它报告自己知道什么：符号、事实、规则、错误案例、门禁拒绝次数。

---

## 4. 审计一段汇编

```bash
# 先用自带的四份试（一份正确，三份各带一处致命缺陷）
sh asm_audit.sh samples/bug_stack.s
sh asm_audit.sh samples/ok_accum.s

# 审计自己的：从 C 生成汇编，再交给它
gcc -O0 -S your.c -o your.s
sh asm_audit.sh your.s

# 一次多份，最后一个参数是已存在的目录，就当卷宗输出位置
sh asm_audit.sh a.s b.s c.s /tmp/cases
```

判词落在 `cold_repo/asm_cases/<文件名>.s.txt`（或你指定的目录）。

**它不编译、不反汇编、不执行你的代码。** 它只做寄存器记账（相对进函数时 rsp=0：`pushq -8`、`popq +8`、`subq $N -N`、`call` 对齐判据 `(off-8)%16==0`），然后靠 `cold_repo/rules/R_ABI_*.rule` 推。所以：

- 删掉那几条规则，它就只会记账、不会判死——判断确实来自规则，不是硬编码
- 第一次跑如果提示"ABI 公理不在冷记忆里"，它会自动用 `asm_abi_training.txt` 教一遍，幂等，不会写两份

覆盖范围与漏诊边界见 [ASM_AUDIT.md](ASM_AUDIT.md)。

---

## 5. 冷记忆怎么管

`cold_repo/` 是个独立的 git 仓库，带着规则库和完整提交历史。git 不接受嵌套仓库（外层只记一个 gitlink，clone 下来是空目录），所以整库打包成 `cold_repo.tar.xz` 随源码分发。程序启动时走三段门禁：

1. `cold_repo/` 已存在 → 直接挂载，**绝不覆盖**（哪怕它是空的，或被你改乱了）
2. 目录不存在、`cold_repo.tar.xz` 在 → 自动解压还原
3. 两者都没有 → 初始化一个空库

所以 clone 下来第一次运行会看到 `[CausalNode] 冷记忆库已就绪。`，规则和提交历史一起回来。

```bash
git -C cold_repo log --oneline | head    # 学过哪些法则，按时间倒序
git -C cold_repo tag                     # error_* 标签 = 错误修正的记录点
git -C cold_repo show HEAD~3:rules/X.rule # 某条规则三版之前长什么样
```

每条 `.rule` 文件带结构化字段（`# premise:` / `# conclusion:` / `# vartype:` / `# support:`），人和机器都能读，重启时原样回载。

**想从零开始**：删掉 `cold_repo/rules/` 下除种子外的文件即可；种子规则硬编码在 `engine_load_seed_rules` 里，删不掉。删之前先 `git -C cold_repo log` 看一眼，学了很久的东西别顺手扔了。

**别把整个 `cold_repo/` 目录删掉**：那样下次启动会从 `cold_repo.tar.xz` 原样还原，等于白删。要清空就清空目录里面的规则文件，保留目录本身。

---

## 6. A/B 与压测

| 变量 | 作用 | 典型用法 |
|---|---|---|
| `AIC_NO_GIT=1` | 只推理，不落盘 | `AIC_NO_GIT=1 ./aic_seed train big.txt` 量引擎速度，不被磁盘拖累 |
| `AIC_CONVERGE_N=<N>` | 覆盖收敛阈值（默认 100） | `AIC_CONVERGE_N=1000000` 关掉收敛，看放开后会多出哪些规则 |
| `AIC_LEGACY=1` | 走旧推理路径 | 对照用，确认新路径没改变结论 |

A/B 的正确读法：**阈值关掉规则变多、判定不变**，说明收敛只动知识边界、不动判断。如果判定跟着变了，那是有案例依赖了本该被收敛掉的候选，需要复核。

---

## 7. 排错

| 现象 | 原因 | 处理 |
|---|---|---|
| `判定不符=N` | 规则库与预期不一致 | 看该案例的 `EXPECT` 是否被更一般的规则覆盖；用 `explain` 反查依据 |
| `规则=N(生效M)`，M 远小于 N | 大量规则被类型门禁判死 | 检查 `DECL`/`SIG` 是否缺；缺类型时谓词退化为 `*`，规则会被静态拒 |
| 审计"观察不足"、没判死 | 只记账到一半就断了 | 只认 AT&T 64 位寄存器名；检查是否用了 32 位名或 Intel 语法 |
| `[Git] ...` 后面没有新提交 | `git` 未装，或冷库无身份 | 装上 `git`；程序会补一个仓库局部身份，仍失败就手动 `git -C cold_repo config user.email` |
| `收敛：拦截同构候选=0` | 候选还不够多，或阈值被调大 | 正常。回归里那条断言要求 ≥1，用的是专门构造的探针文件 |
| 跑完 `git status` 看见规则文件有改动 | 运行会刷新规则的 `support` / `origin` 字段 | 正常。规则是学习状态，不是只读配置。产物与日志已被 `.gitignore` 排除 |

---

## 8. 清理

```bash
rm -f aic_seed aic_harvest data/*.log     # 产物与运行日志
rm -rf cold_repo/asm_cases                # 审计卷宗
rm -rf cold_repo/.git                     # 连冷记忆的版本历史一起清（不可逆）
```

`cold_repo/rules/` 里的规则不会被上面这些命令删掉——那是它的知识，删了就得重教。

连 `cold_repo/` 整个目录一起删也不会真的清空：下次启动会检测到 `cold_repo.tar.xz`，自动解压还原出打包时的规则和历史。这是保护机制，不是 bug——误删了能救回来。

---

## 9. 从 C++ 源码收割案例（Firefox 145）

默认收割只认 Linux 内核的 `kmalloc` / `kfree` / `mutex_lock`。`--cpp` 打开 C++ 模式：目录扫描纳入 `.cc` / `.cpp` / `.cxx`，识别 `new`、`MakeUnique`、`moz_xmalloc` 分配，`delete` 释放，以及 `MutexAutoLock` 的 RAII 配对。

```bash
./aic_harvest --cpp --dir <源码目录>/xpcom --dir <源码目录>/mfbt \
              --max-files 400 --max-lock 200 \
              -o firefox_cpp_training.txt -i evidence/firefox_index.tsv
./aic_seed train firefox_cpp_training.txt
```

两条纪律，别绕过去：

- `new` 和 `MakeUnique` 失败时抛异常，**不会返回空**，所以它们不进「分配即判空」法则，只记证据并参与释放配对。真正可能返回空的 `malloc` / `moz_xmalloc` / `PR_Malloc` 照常参与判空教学。把前者当后者教，是在教错误规则。
- `MutexAutoLock guard(mtx)` 出作用域自动解锁，收割器把函数末行当作解锁点，因此这类站点都是配对正例；不存在「加锁后忘了 unlock」这种负例。

证据只写相对 `--dir` 源码根的路径。只传单个文件而不给 `--dir` 时，证据只留文件名，绝不写本机绝对路径。
