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

<img src="docs/logo.png" width="96" align="right" alt="CausalNode">

# CausalNode

一个用 C 写的规则推演内核。**它不靠权重，靠规则**：前提成立，结论才成立；缺一条前提，它就不说话。

规则是从真实源码和汇编里学来的，学到的每一条都落进自带版本管理的冷记忆库，能回溯到出处，也能用一句话讲清"凭什么这么说"。归档用文言。

半成品，但它是真的在跑。

---

## 状态

Versioning: This alpha release is versioned 0.01.0 for build-tool compatibility. The project's intended version is 0.01, in homage to the early Linux kernel versioning. 0.01.0 and 0.01 refer to the same release.

- `sh build.sh` 一条命令编译并跑通内置演示，无第三方依赖
- **13 套回归、4733 个判定案例，全部 0 不符**，其中 4230 例来自 Linux 7.3、248 例来自 Firefox 145 的 C++ 源码
- 法则库 **97 条**，锁在 `cold_repo/rules/`，每条带来源与支持度。跑训练会往上加——起点不同（冷库有无历史）学到的条数会略有差异，这是它真在学，不是固定表。
- 指令级审计可用：喂一段 x86-64 汇编，指出栈不平衡、callee-saved 寄存器未存就覆盖、call 点未 16 字节对齐

<img src="docs/screens/01_train_all_pass.png" width="880" alt="全量回归输出">

## 它不是什么

这一节比上面重要。

- **不是大模型。** 没有权重、没有向量检索、没有概率打分。同一份输入，终判结论每次都一样（探索分支用 `/dev/urandom` 真随机，但不参与判定）。
- **不从自然语言自学。** 规则来自人投喂的结构化案例。它不会读一篇文章然后"领悟"，那不是它现在的能力。
- **不是通用问答。** 只答规则库里有的；没有就明说没有，不编。
- **没有感知层。** 不读图、不读语音、不接对话。

## 它怎么工作

**1. 事实是二值的。** 一条事实写成 `主体|谓词|客体`，带极性：`+1` 已知成立，`-1` 已知不成立。没记下就是不知道——不猜，也不给概率。

**2. 规则是三段式。** 若干前提推出一个结论，变量用 `X/Y/Z/W` 占位，`*` 为通配。前提可以是否定的：`!X|入栈|Y` 表示"已知 X 没有入栈"，这不是"不知道"，是确知为假。

**3. 类型门禁先于推理。** 每个谓词声明了参数类型，规则在装载时就做静态检查：类型不匹配的规则直接判死，不进入推理。这一层挡掉的错误比推理层多。

**4. 冲突消解保护元规则。** 当两条规则指向相反结论，先看谁更具体、谁有实证；元规则（记录"该怎么推理"的规则）受保护，不允许被普通规则推翻。

**5. 学到的规则进冷记忆库。** `cold_repo/` 本身是一个 git 仓库：每条重大法则提交一次，错误修正打一个 `error_*` 标签。哪条规则什么时候学的、因为哪个案例、被谁推翻过，都能查。git 不接受嵌套仓库，所以整库打包成 `cold_repo.tar.xz` 随源码分发，首次运行自动解压；已经存在的冷库绝不覆盖。热记忆在进程里，冷记忆在磁盘上，重启即回载。

**6. 收敛闭环防自举膨胀。** 新候选如果与既有法则**同构**，或被既有法则 **θ-包摄**（存在替换使前者前提全落在后者前提里、结论相同），就拒绝入库——派生它不增加任何信息。阈值 100 次实证，可用环境变量做 A/B。

## 快速开始

```bash
git clone <repo> && cd <repo>
sh build.sh          # 编译 + 跑内置演示
sh train_all.sh      # 13 套回归，约一两分钟
```

需要 `gcc`、POSIX `sh`，以及 `tar` + `xz`（首次运行从压缩包还原冷库用）。`git` 可选——装了，学到的法则就有版本历史；没装，推理照样跑，只是不落版本。

## 命令

| 命令 | 作用 |
|---|---|
| `./aic_seed` | 内置演示：从投喂事实到规则固化，全流程 |
| `./aic_seed train <文件>` | 从案例文件训练（`-` 表示读标准输入） |
| `./aic_seed say <主体\|谓词\|客体> [...]` | 投喂事实，让它用自然语言讲出推理 |
| `./aic_seed explain <主体\|谓词\|客体>` | 解释"凭什么能得出这个结论" |
| `./aic_seed report` | 让它报告自己知道什么 |
| `./aic_seed audit <汇编.s> [卷宗目录]` | 指令级推演：寄存器记账 → 规则推演 → 判词 |
| `./aic_seed compress <文本>` | 文言压缩：复杂因果 → 成语槽 |
| `./aic_seed decompress <文本>` | 按需解压，还原原始因果串 |
| `./aic_seed roundtrip <文本>` | 无损自检：压缩再解压，逐字节比对 |
| `./aic_seed archive [clean]` | 两层归档：`.tar` 归档库 + `.xz` 压缩库 |

案例格式见 `train.c` 顶部注释与 `docs/SPEC.md`，示例见 `train_cases.example.txt`。

## 目录

```
.
├── aic.h              公共类型与常量
├── main.c             命令行入口
├── engine.c           推演引擎：合一、类型门禁、冲突消解、收敛判据
├── types.c            类型系统与谓词签名
├── memory.c           热记忆：符号、事实、规则、轨迹
├── git_store.c        冷记忆：规则落盘与版本管理
├── nlg.c              自然语言层：文言铭文 + 白文
├── train.c            案例训练器
├── guard.c            防自毁门禁
├── arena.c            对象池
├── asm_probe.c        指令级审计：寄存器记账，判断交给规则
├── harvest.c          收割器：内核 C 源码，以及 --cpp 下的 C++ 源码（独立二进制）
├── cold_repo.tar.xz   冷记忆库压缩包：规则 + 完整 git 历史，首次运行自动解压
├── cold_repo/rules/   解压后的法则库（运行期数据，不入库），每条带前提/结论/来源/支持度
├── samples/           四份真实汇编：一份正确，三份各带一处致命缺陷
├── *_training.txt     训练案例：ISA、编译、汇编、内核、Firefox C++、多语言、类型、严谨性、ABI
├── docs/              规格、内核收割报告、指令审计卷一、截图
├── build.sh           一键编译 + 演示
└── train_all.sh       全量回归
```

## 已知边界

写在这里，是为了让后来的人不用自己撞一遍。

- **只覆盖两类"看得见"的东西**：C 源码的结构（alloc/free、lock 配对、非空检查）和 x86-64 汇编的栈与寄存器。不是静态分析器，不做跨过程分析。
- **审计只认 AT&T 语法的 64 位寄存器名**，只覆盖三类缺陷（栈不平衡、callee-saved 未存即覆盖、call 点未对齐）。跨函数调用和 xmm 不跟踪。给怪写法可能漏诊——漏诊不是误判。
- **判断全部来自规则，不是硬编码。** 删掉 `cold_repo/rules/R_ABI_*.rule`，审计器只会记账、不会判死。这是特性，也是它能被检验的原因。
- **收敛阈值 100 是经验值。** 不是推导出来的最优解。
- **文言层是模板生成，不是创作。** 它保证措辞可复现、可逐字回到规则三元组，不保证文采。

## 协议

GPLv3，全文见 `LICENSE`。

## 联系

- 邮箱：wh_12_sail@outlook.com
- QQ 群：784968803

一个人做不完，多个人可以。缺什么、哪条判错，都欢迎直接开 issue。
