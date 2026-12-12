/*
 * CausalNode - Rule-based inference kernel
 * Copyright (C) 2026 wh12sail <wh_12_sail@outlook.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Version: 0.01.0
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * ------------------------------------------------------------------
 * 中文说明：本文件是 CausalNode 规则推演内核的一部分，采用 GPLv3 授权。
 * 上述英文声明为具有法律效力的正式文本，本段中文仅为便利阅读，
 * 如与英文原文存在歧义，以英文原文为准。
 * ------------------------------------------------------------------
 */

#include "aic.h"
#include <stdlib.h>

/*
 * 模块1：Arena 内存竞技场
 * 全系统只在启动时 malloc 一次；每次推理结束 offset=0，O(1) 回收热记忆。
 */
int arena_init(Arena *a, size_t capacity)
{
    if (!a) return -1;
    a->buffer = (unsigned char *)malloc(capacity);
    if (!a->buffer) return -1;
    a->capacity = capacity;
    a->offset = 0;
    return 0;
}

void arena_destroy(Arena *a)
{
    if (!a) return;
    free(a->buffer);
    a->buffer = NULL;
    a->capacity = 0;
    a->offset = 0;
}

void arena_reset(Arena *a)
{
    if (a) a->offset = 0;
}

void *arena_alloc(Arena *a, size_t size)
{
    size_t aligned;
    if (!a || !a->buffer) return NULL;
    aligned = (a->offset + 7u) & ~((size_t)7u);
    if (aligned + size > a->capacity) return NULL;
    a->offset = aligned + size;
    return a->buffer + aligned;
}
