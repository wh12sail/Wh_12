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
#include <ctype.h>

/*
 * 模块5：防自毁门禁
 * 1) origin 为空/纯空白 -> 拒绝入库
 * 2) 新规则与已验证核心规则前提相同但结论冲突 -> 触发冲突消解，保护元规则
 */
int guard_check_origin(const char *origin)
{
    if (!origin) return -1;
    while (*origin) {
        if (!isspace((unsigned char)*origin)) return 0;
        origin++;
    }
    return -1;
}

int guard_fact(Brain *b, const Fact *f)
{
    if (!b || !f) return -1;
    return guard_check_origin(f->origin);
}

int guard_rule(Brain *b, const Rule *r)
{
    int i, p, k;
    if (!b || !r) return -1;
    if (guard_check_origin(r->origin) != 0) return -1;

    for (i = 0; i < b->rule_count; i++) {
        Rule *core = &b->rules[i];
        int same = 1;
        if (!core->active || core->verified_count <= 0) continue;
        /* 被反例削过的规则不再有资格当"核心"，不能拿它挡别人 */
        if (core->refute_count > 0) continue;
        if (core->premise_count != r->premise_count) continue;

        for (p = 0; p < core->premise_count && same; p++) {
            if ((core->premise_polarity[p] ? core->premise_polarity[p] : 1) !=
                (r->premise_polarity[p] ? r->premise_polarity[p] : 1)) {
                same = 0;
                break;
            }
            for (k = 0; k < 3; k++) {
                if (core->premises[p][k] != r->premises[p][k]) {
                    same = 0;
                    break;
                }
            }
        }
        if (!same) continue;

        /* 只保护已充分验证的元规则（>=100）；普通规则允许同前提推出兼容的后续结论。
         * 自举链合成会产生“同前提、不同后续结论”的候选，不能一概当作冲突。
         * 结论相反极性仍然冲突。 */
        if (core->conclusion_polarity != r->conclusion_polarity) return 1;
        if (core->verified_count >= 100 && core->conclusion[1] != r->conclusion[1])
            return 1;
    }
    return 0;
}
