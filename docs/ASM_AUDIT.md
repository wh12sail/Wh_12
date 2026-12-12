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

# 指令级审计卷一：四份 x86-64 汇编的判定记录

> 由 `sh asm_audit.sh` 生成。样本取自 `gcc -O0 -S` 的真实输出，每条只改一处。
> 判断全部来自 `cold_repo/rules/R_ABI_*.rule` 的规则链，不含任何权重。

## `samples/ok_accum.s`

```
[2] 寄存器状态推演（机械记账，不含判断）
  accum          指令=21  返回时rsp=+0 调用=0(未对齐0)
  weighted       指令=25  返回时rsp=+0 调用=0(未对齐0)

[3] 函数 accum 的推演链
  （该函数未触发任何规则：观察不足或已合于约定）

[4] 判曰：无违于 System V 之约，可也。

[3] 函数 weighted 的推演链
  （该函数未触发任何规则：观察不足或已合于约定）

[4] 判曰：无违于 System V 之约，可也。

[5] 卷宗已归档：/tmp/ok_accum.s.txt

审计结论：2 个函数中 0 个存在致命缺陷
```

## `samples/bug_stack.s`

```
[2] 寄存器状态推演（机械记账，不含判断）
  accum          指令=20  返回时rsp=-8 调用=0(未对齐0)
  weighted       指令=24  返回时rsp=-8 调用=0(未对齐0)

[3] 函数 accum 的推演链
  R_ABI_STACK_UNBAL
      据 accum|栈平衡|是（已知不成立）
    => 推出 accum|未复|栈
  R_ABI_STACK_V
      据 accum|未复|栈
    => 推出 accum|违反|SystemVABI
  R_ABI_VERDICT
      据 accum|违反|SystemVABI
    => 推出 accum|存在|致命缺陷

[4] 判曰：举栈而不知收，反时遗 8 字节于栈上。凡此皆戾于 System V 之约，故判为致命之疾。

[3] 函数 weighted 的推演链
  R_ABI_STACK_UNBAL
      据 weighted|栈平衡|是（已知不成立）
    => 推出 weighted|未复|栈
  R_ABI_STACK_V
      据 weighted|未复|栈
    => 推出 weighted|违反|SystemVABI
  R_ABI_VERDICT
      据 weighted|违反|SystemVABI
    => 推出 weighted|存在|致命缺陷

[4] 判曰：举栈而不知收，反时遗 8 字节于栈上。凡此皆戾于 System V 之约，故判为致命之疾。

[5] 卷宗已归档：/tmp/bug_stack.s.txt

审计结论：2 个函数中 2 个存在致命缺陷
```

## `samples/bug_clobber.s`

```
[2] 寄存器状态推演（机械记账，不含判断）
  accum          指令=21  返回时rsp=+0 调用=0(未对齐0)
  weighted       指令=26  返回时rsp=+0 调用=0(未对齐0) 覆写:rbx(未存)

[3] 函数 accum 的推演链
  （该函数未触发任何规则：观察不足或已合于约定）

[4] 判曰：无违于 System V 之约，可也。

[3] 函数 weighted 的推演链
  R_ABI_CS_CLOBBER
      据 weighted|覆写|rbx
      据 weighted|入栈|rbx（已知不成立）
    => 推出 weighted|破坏|rbx
  R_ABI_CS_V
      据 weighted|破坏|rbx
    => 推出 weighted|违反|SystemVABI
  R_ABI_VERDICT
      据 weighted|违反|SystemVABI
    => 推出 weighted|存在|致命缺陷

[4] 判曰：覆 rbx 之旧而未先存其值。凡此皆戾于 System V 之约，故判为致命之疾。

[5] 卷宗已归档：/tmp/bug_clobber.s.txt

审计结论：2 个函数中 1 个存在致命缺陷
```

## `samples/bug_align.s`

```
[2] 寄存器状态推演（机械记账，不含判断）
  print_banner   指令=3   返回时rsp=+0 调用=1(未对齐1)

[3] 函数 print_banner 的推演链
  R_ABI_ALIGN_V
      据 print_banner|失齐于|调用点
    => 推出 print_banner|违反|SystemVABI
  R_ABI_VERDICT
      据 print_banner|违反|SystemVABI
    => 推出 print_banner|存在|致命缺陷

[4] 判曰：呼外时栈未十六之齐（1 处）。凡此皆戾于 System V 之约，故判为致命之疾。

[5] 卷宗已归档：/tmp/bug_align.s.txt

审计结论：1 个函数中 1 个存在致命缺陷
```

## 收敛 A/B（同一份探针数据，唯一变量是阈值）

```
$ AIC_NO_GIT=1 AIC_CONVERGE_N=1000000 ./aic_seed train convergence_probe.txt
[归纳] 由 CV_DUP_A 与 CV_DUP_B 最小一般化出模式
案例=17 判定不符=0 事实=259 规则=97(生效95) 错误案例=0 冲突=0
收敛：拦截同构候选=0 条（阈值 1000000 次实证）

$ AIC_NO_GIT=1 ./aic_seed train convergence_probe.txt
[归纳] 由 CV_DUP_A 与 CV_DUP_B 最小一般化出模式
[收敛] 拒绝候选 BOOT_GEN_0_1_CV_DUP_B：被既有法则蕴含： R_CV_LAW（实证 121 次 ≥ 阈值 100），再派生不增信息
案例=17 判定不符=0 事实=259 规则=96(生效94) 错误案例=0 冲突=0
收敛：拦截同构候选=1 条（阈值 100 次实证）
```
