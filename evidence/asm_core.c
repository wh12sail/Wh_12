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

/* 汇编公理证据源：用 gcc -S -O0 真实编译，提取 x86-64 AT&T 语法指令。
 * 覆盖：算术、循环、条件分支、数组、指针、栈帧、调用约定、寄存器宽度。
 * 所有训练案例的助记符必须来自本文件真实生成的 .s，不允许编造。 */

int global_counter = 10;                 /* 全局变量：直接寻址 */

static int add_sub(int a, int b)
{
    int s = a + b;                       /* addl */
    int d = a - b;                       /* subl */
    return s + d;
}

static int mul_div(int a, int b)
{
    int p = a * b;                       /* imull */
    int q = a / b;                       /* idivl + cdq */
    return p + q;
}

int sum_loop(int n)
{
    int total = 0;                       /* movl $0, 立即数 */
    int i;
    for (i = 0; i < n; i++)              /* cmpl / jge / jmp */
        total += i;                      /* addl */
    return total;
}

int sign_of(int x)
{
    if (x > 0)                           /* cmpl / jle */
        return 1;
    return -1;
}

int array_at(int *arr, int idx)
{
    return arr[idx];                     /* 缩放寻址 (,%rax,4) */
}

int deref(int *p)
{
    return *p;                           /* 间接寻址 (%rax) */
}

long widen(int x)
{
    return (long)x;                      /* movslq 符号扩展 */
}

int core_demo(void)
{
    int arr[3] = { 11, 22, 33 };        /* 局部数组，movl 立即数初始化 */
    int r = add_sub(7, 3);              /* 参数传递 %edi/%esi + call */
    r += mul_div(r, 2);
    r += sum_loop(5);
    r += sign_of(r);
    r += array_at(arr, 1);
    r += deref(&arr[0]);
    global_counter = r;                 /* 全局变量写回 */
    return (int)widen(r);
}
