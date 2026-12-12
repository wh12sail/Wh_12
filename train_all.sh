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

# 全量训练跑一遍：九套案例，按"从世界知识到推理纪律、再到真实源码"的顺序。
# kernel_harvest_training.txt 由 aic_harvest 从真实 Linux 7.3 源码生成，
# 跑之前先收割：./aic_harvest --dir <内核目录> --max-files 25 --max-lock 60
# 用法：sh train_all.sh
# 幂等：同名规则按本轮授课内容重写，不会并列两份，重复执行结果一致。
set -e
cd "$(dirname "$0")"

[ -x ./aic_seed ] || sh build.sh >/dev/null

FAIL=0
run() {
    printf '%-31s' "$1"
    out=$(./aic_seed train "$1" 2>/dev/null | grep -E '案例=[0-9]+ 判定不符=[0-9]+' | tail -1)
    echo "$out"
    case "$out" in
        *"判定不符=0"*) ;;
        *) FAIL=$((FAIL + 1)) ;;
    esac
}

echo "========== 全量训练 =========="
run isa_training.txt
run compile_axiom_training.txt
run assembly_training.txt
run kernel_bootstrap_training.txt
run multilang_training.txt
run bootstrap_meta.txt
run rigor_training.txt
run type_training.txt
run asm_abi_training.txt
run kernel_harvest_training.txt
# 大范围收割（fs 500 + mm 164 个源文件，4230 个案例）。没有收割产物就跳过。
if [ -f kernel_harvest_big.txt ]; then
    run kernel_harvest_big.txt
fi

# Firefox 145 的 C++ 收割（new/MakeUnique/RAII 锁，248 案例）。没有产物就跳过。
if [ -f firefox_cpp_training.txt ]; then
    run firefox_cpp_training.txt
fi

# 收敛探针：只在内存里跑（AIC_NO_GIT=1），不写冷记忆。
# 断言两件事：判定 0 不符，且同构候选确实被拦下（拦截数 > 0）。
if [ -f convergence_probe.txt ]; then
    printf '%-31s' convergence_probe.txt
    probe=$(AIC_NO_GIT=1 ./aic_seed train convergence_probe.txt 2>/dev/null \
            | grep -E '判定不符=|收敛：拦截' | tr '\n' ' ')
    echo "$probe"
    case "$probe" in
        *"判定不符=0"*"拦截同构候选=1"*) ;;
        *) FAIL=$((FAIL + 1)); echo "  收敛探针未按预期拦截同构候选" ;;
    esac
fi

# 指令级审计回归：三段带 bug 的汇编必须被判死，一份正确的必须放过。
# 这段不是在测"能不能跑"，是在测"判断有没有失准"——
# 少判一个是漏诊，多判一个是误诊，两者都要算失败。
if [ -f samples/bug_stack.s ]; then
    printf '%-31s' "samples/ (asm audit)"
    ASMTMP="${TMPDIR:-/tmp}/aic_asm_cases"
    mkdir -p "$ASMTMP"
    ok=1
    ./aic_seed audit samples/bug_stack.s   "$ASMTMP" 2>/dev/null | grep -q "2 个函数中 2 个存在致命缺陷" || ok=0
    ./aic_seed audit samples/bug_clobber.s "$ASMTMP" 2>/dev/null | grep -q "2 个函数中 1 个存在致命缺陷" || ok=0
    ./aic_seed audit samples/bug_align.s   "$ASMTMP" 2>/dev/null | grep -q "1 个函数中 1 个存在致命缺陷" || ok=0
    ./aic_seed audit samples/ok_accum.s    "$ASMTMP" 2>/dev/null | grep -q "2 个函数中 0 个存在致命缺陷" || ok=0
    if [ "$ok" -eq 1 ]; then
        echo "三病皆中，良品不冤 -> 判定一致"
    else
        echo "审计判定与预期不符"
        FAIL=$((FAIL + 1))
    fi
fi

echo "=============================="
if [ "$FAIL" -eq 0 ]; then
    echo "全部通过：没有判定不符的案例。"
else
    echo "有 $FAIL 套案例存在判定不符，需要复核。"
fi
exit "$FAIL"
