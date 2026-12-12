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

CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -O2
CPPFLAGS += -D_POSIX_C_SOURCE=200809L

OBJS = main.o arena.o guard.o engine.o types.o memory.o git_store.o train.o nlg.o asm_probe.o
TARGET = aic_seed

# 内核收割器：独立二进制，只依赖源码，不依赖 Brain
HARVEST = aic_harvest
HARVEST_SRC = harvest.c

all: $(TARGET) $(HARVEST)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c aic.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(HARVEST): $(HARVEST_SRC)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET) $(HARVEST) harvest.o

.PHONY: all clean
