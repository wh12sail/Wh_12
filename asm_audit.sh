#!/bin/sh
# CausalNode - Rule-based inference kernel
# Copyright (C) 2026 wh12sail <wh_12_sail@outlook.com>
# SPDX-License-Identifier: GPL-3.0-or-later
# Version: 0.01.0
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# ------------------------------------------------------------------
# 中文说明：本文件是 CausalNode 规则推演内核的一部分，采用 GPLv3 授权。
# 上述英文声明为具有法律效力的正式文本，本段中文仅为便利阅读，
# 如与英文原文存在歧义，以英文原文为准。
# ------------------------------------------------------------------

# 外部接口：把一段真实 x86-64 汇编交给符号引擎，做指令级寄存器推演。
#
# 用法：
#   sh asm_audit.sh <文件.s> [更多文件.s ...] [卷宗目录]
#
# 它做三件事，顺序不能换：
#   1) 确认 ABI 公理已在冷记忆里（没有就先教一遍；同名规则就地重写，幂等）
#   2) aic_seed audit：记账 -> 投事实 -> 规则推演 -> 出判词
#   3) 卷宗落到 cold_repo/asm_cases/（末尾给一个已存在的目录即可改）
#
# 注意：这里没有编译器、没有反汇编器、不执行目标代码。
# 判断完全来自规则链——删掉 cold_repo/rules/R_ABI_*.rule，它只能记账不能判。
set -e
cd "$(dirname "$0")"

if [ ! -f "$1" ]; then
    echo "用法: sh asm_audit.sh <文件.s> [更多文件.s ...] [卷宗目录]"
    exit 2
fi

[ -x ./aic_seed ] || sh build.sh >/dev/null

if [ ! -f cold_repo/rules/R_ABI_VERDICT.rule ]; then
    echo "[准备] ABI 公理不在冷记忆里，先教一遍..."
    ./aic_seed train asm_abi_training.txt >/tmp/aic_asm_axioms.log 2>&1
fi

# 参数里凡是指向已有目录的，当作卷宗目录；其余都是输入文件
OUT="cold_repo/asm_cases"
FILES=""
for a in "$@"; do
    if [ -d "$a" ]; then OUT="$a"; else FILES="$FILES $a"; fi
done
mkdir -p "$OUT"

RC=0
for f in $FILES; do
    ./aic_seed audit "$f" "$OUT" || RC=$?
done
exit $RC
