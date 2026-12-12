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

# 一键编译 + 运行：不依赖 make，也不需要给本脚本 x 权限
# 用法：sh build.sh   （用 sh 解释器执行，脚本本身不必 chmod +x）
set -e
cd "$(dirname "$0")"

MISSING=""
for f in aic.h main.c arena.c guard.c engine.c types.c memory.c git_store.c train.c nlg.c asm_probe.c dict.txt; do
    [ -f "$f" ] || MISSING="$MISSING $f"
done
if [ -n "$MISSING" ]; then
    echo "[错误] 当前目录缺少文件:$MISSING"
    echo "请把完整工程包 aic_seed_full.tar.gz 全部解压到本目录后再运行。"
    exit 1
fi

echo "[1/2] 正在用 gcc 编译（绕过 make）..."
gcc -D_POSIX_C_SOURCE=200809L -std=c99 -Wall -Wextra -O2 \
    -o aic_seed main.c arena.c guard.c engine.c types.c memory.c git_store.c train.c nlg.c asm_probe.c
chmod +x aic_seed
gcc -D_POSIX_C_SOURCE=200809L -std=c99 -Wall -Wextra -O2 -o aic_harvest harvest.c
echo "[2/2] 编译完成，产物权限: $(ls -l aic_seed | cut -d' ' -f1)"
echo "      开始运行演示..."
./aic_seed
