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

	.file	"bug_align.c"
	.text
	.section	.rodata
.LC0:
	.string	"boot"
	.text
	.globl	print_banner
	.type	print_banner, @function
print_banner:
	leaq	.LC0(%rip), %rdi
	call	puts
	ret
	.size	print_banner, .-print_banner
	.ident	"GCC: (Debian 16.2.0-4) 16.2.0"
	.section	.note.GNU-stack,"",@progbits
