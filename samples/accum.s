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

	.file	"accum.c"
	.text
	.globl	accum
	.type	accum, @function
accum:
	testl	%esi, %esi
	jle	.L4
	movq	%rdi, %rax
	movslq	%esi, %rsi
	leaq	(%rdi,%rsi,8), %rcx
	movl	$0, %edx
	.p2align 4
.L3:
	addq	(%rax), %rdx
	addq	$8, %rax
	cmpq	%rcx, %rax
	jne	.L3
.L1:
	movq	%rdx, %rax
	ret
.L4:
	movl	$0, %edx
	jmp	.L1
	.size	accum, .-accum
	.globl	weighted
	.type	weighted, @function
weighted:
	testl	%esi, %esi
	jle	.L9
	movslq	%esi, %rsi
	movl	$1, %eax
	movl	$0, %edx
	addq	$1, %rsi
	.p2align 5
.L8:
	movq	%rax, %rcx
	imulq	-8(%rdi,%rax,8), %rcx
	addq	%rcx, %rdx
	addq	$1, %rax
	cmpq	%rsi, %rax
	jne	.L8
.L6:
	movq	%rdx, %rax
	ret
.L9:
	movl	$0, %edx
	jmp	.L6
	.size	weighted, .-weighted
	.ident	"GCC: (Debian 16.2.0-4) 16.2.0"
	.section	.note.GNU-stack,"",@progbits
