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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static clock_t g_think_ticks;   /* 推理累计时钟，用于定位性能瓶颈 */

/*
 * 阶段2：外部投喂训练接口
 *
 * 案例文件格式（纯文本，key=value，空行或 CASE= 分隔案例，# 开头为注释）：
 *
 *   CASE=E002
 *   TYPE=negative
 *   FACT=文件A|哈希一致|文件B
 *   EXPECT=文件A|同源|文件B
 *   INFER=0
 *   REASON=把单一弱证据当成终判结论
 *   FLAW=仅凭哈希一致即判定文件同源
 *   FIX=必须引入实体内容二次核验后方可终判
 *   CHAIN=哈希一致 -> 需二次核验 -> 实体一致 -> 同源
 *   FIX_RULE=FIX_E002
 *   RULE_PREMISE=X|哈希一致|Y
 *   RULE_CONCLUSION=X|需二次核验|Y
 *
 * 字段说明：
 *   TYPE=positive|negative   正向固化 / 反向纠错
 *   FACT=                    可重复，投喂的事实（A|B|C，极性默认 +1）
 *                            "!" 前缀表示该事实被显式判假（已知不成立）
 *   EXPECT=                  要检查的结论三元组
 *   INFER=1|0                1=应当推出，0=应被门禁抑制
 *   REASON/FLAW/FIX/CHAIN    错误经验四字段（negative 必填）
 *   FIX_RULE=                要写入冷记忆的规则 ID（可选）
 *   RULE_PREMISE=            规则前提，可重复（最多 4 条），X/Y/Z/W 为变量
 *                            "!" 前缀 = 否定前提（除非…不成立）
 *   RULE_CONCLUSION=         规则结论，X/Y/Z/W 为变量
 *   RULE_POLARITY=           结论极性，默认 +1
 *   GENERALIZE=1             允许本案例参与跨案例最小一般化
 *   REFUTE=规则ID            点名用本案例证伪该规则（可重复，最多 4 条）
 *   DECL=名称:类型           显式声明实体类型，覆盖词法猜测（如 DECL=猫:animal）
 *   SIG=谓词:类型>类型       声明谓词签名，主语类型>宾语类型（如 SIG=位于:file>host）
 *                            类型名可写 file/文件、host/主机、process/进程 …
 *                            用 * 表示"该位置不设限"
 *   EXPECT_TYPERR=次数       断言本案例产生的类型拒写入次数（缺省不检查）
 *                            0 = 应当由合一阶段（而不是写入阶段）挡下
 *
 * 自举扩展：正向案例成功后会尝试从推理轨迹归纳候选规则（链合成），
 * 候选被两个独立案例确认、且前提确实可触发后晋升为正式规则并写入 cold_repo；
 * 反向案例即使不写 FIX_RULE，也会从 FIX/CHAIN 自动生成修正候选。
 * REFUTE= 则走反方向：削证据计数，削到零即停用——知识因此可以被证伪。
 */

#define TRAIN_LINE_CAP 512
#define TRAIN_RULE_PREMISE_CAP AIC_PREMISE_CAP

static void trim(char *s)
{
    char *p = s;
    size_t n;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

/* 解析 "A|B|C"；X/Y/Z/W 映射为变量，其余文本 intern 为符号 */
static int parse_triple(Brain *b, const char *text, int out[3], const char *origin)
{
    char buf[TRAIN_LINE_CAP];
    char *tok[3];
    int i, n = 0;
    snprintf(buf, sizeof(buf), "%s", text ? text : "");
    tok[n++] = buf;
    for (i = 0; buf[i]; i++) {
        if (buf[i] == '|') {
            buf[i] = '\0';
            if (n < 3) tok[n++] = buf + i + 1;
        }
    }
    if (n != 3) return -1;
    for (i = 0; i < 3; i++) {
        trim(tok[i]);
        if (strcmp(tok[i], "X") == 0) out[i] = AIC_VAR_X;
        else if (strcmp(tok[i], "Y") == 0) out[i] = AIC_VAR_Y;
        else if (strcmp(tok[i], "Z") == 0) out[i] = AIC_VAR_Z;
        else if (strcmp(tok[i], "W") == 0) out[i] = AIC_VAR_W;
        else if (strcmp(tok[i], "*") == 0 || tok[i][0] == '\0') out[i] = AIC_WILDCARD;
        else out[i] = engine_sym_intern(b, tok[i], 1, origin);
        /* 变量与通配 0 合法；普通符号必须 intern 成功（>0） */
        if (!(out[i] <= AIC_VAR_X && out[i] >= AIC_VAR_W) &&
            out[i] != AIC_WILDCARD && out[i] <= 0) return -1;
    }
    return 0;
}

static void case_reset(TrainCase *c)
{
    int i;
    memset(c, 0, sizeof(*c));
    c->expect_polarity = 1;
    c->rule_conclusion_polarity = 1;   /* 缺省结论为正极性，否则规则推出极性0的事实 */
    c->should_infer = 1;
    c->expect_typerr = -1;             /* 缺省不检查类型拒绝次数 */
    for (i = 0; i < AIC_PREMISE_CAP; i++) c->rule_premise_polarity[i] = 1;
}

static int case_add_fact(TrainCase *c, Brain *b, const char *text, const char *origin)
{
    int tri[3], id, pol = 1;
    char buf[TRAIN_LINE_CAP];
    if (c->fact_count >= AIC_TRAIN_FACT_CAP) return -1;
    snprintf(buf, sizeof(buf), "%s", text ? text : "");
    /* "!" 前缀表示该事实被明确判为假：这是"已知不成立"，不是"不知道" */
    if (buf[0] == '!') {
        pol = -1;
        memmove(buf, buf + 1, strlen(buf));
    }
    if (parse_triple(b, buf, tri, origin) != 0) return -1;
    /* 变量不能出现在事实里 */
    if (tri[0] <= 0 || tri[1] <= 0 || tri[2] <= 0) return -1;
    id = c->fact_count++;
    memcpy(c->facts[id], tri, sizeof(tri));
    c->polarities[id] = pol;
    return 0;
}

/* DECL=猫:animal —— 显式类型声明。类型必须"先声明（或先被词法认出）才设防"，
 * 未知类型一律放行，所以声明是给检查开闸，而不是给数据挑刺。 */
static void apply_decl(Brain *b, const char *val, const char *origin)
{
    char buf[256], *colon;
    int t;
    if (!val) return;
    snprintf(buf, sizeof(buf), "%s", val);
    colon = strrchr(buf, ':');
    if (!colon) {
        fprintf(stderr, "[类型] DECL 格式应为 名称:类型，已忽略: %s\n", val);
        return;
    }
    *colon = '\0';
    trim(buf);
    t = engine_type_parse(colon + 1);
    if (t < 0) {
        fprintf(stderr, "[类型] 不认识的类型名 %s（DECL=%s）\n", colon + 1, val);
        return;
    }
    if (!buf[0]) {
        fprintf(stderr, "[类型] DECL 缺少名称: %s\n", val);
        return;
    }
    engine_type_declare(b, buf, t, origin);
}

/* SIG=位于:file>host —— 谓词签名，主语类型>宾语类型，* 表示该位置不设限 */
static void apply_sig(Brain *b, const char *val, const char *origin)
{
    char buf[256], *colon, *gt;
    int a1, a2, pred;
    if (!val) return;
    snprintf(buf, sizeof(buf), "%s", val);
    colon = strrchr(buf, ':');
    gt = colon ? strchr(colon, '>') : NULL;
    if (!colon || !gt) {
        fprintf(stderr, "[类型] SIG 格式应为 谓词:主语类型>宾语类型，已忽略: %s\n", val);
        return;
    }
    *colon = '\0';
    *gt = '\0';
    trim(buf);
    trim(colon + 1);
    trim(gt + 1);
    a1 = engine_type_parse(colon + 1);
    a2 = engine_type_parse(gt + 1);
    if (a1 < 0 || a2 < 0) {
        fprintf(stderr, "[类型] SIG 含不认识的类型名: %s\n", val);
        return;
    }
    pred = engine_sym_intern(b, buf, 2, origin);
    if (pred <= 0) {
        fprintf(stderr, "[类型] SIG 的谓词无法登记: %s\n", buf);
        return;
    }
    engine_pred_set_sig(b, pred, a1, a2);
    printf("[类型] 签名 %s : %s × %s\n", buf, engine_type_name(a1), engine_type_name(a2));
}

/* 推理前：把案例声明的规则加载进规则库，使其参与本轮推理。
 * 返回 1=已加载规则，0=该案例无规则。
 *
 * 同名规则就地替换（重新授课），绝不并列两份：
 * 同一 rule_id 出现两条会使证伪、溯源、commit 全都指向不明。
 * 历史痕迹不丢——每一轮的状态都提交在 Git 里。
 */
static int case_load_rule(Brain *b, const TrainCase *c)
{
    Rule r;
    Rule *slot = NULL;
    int i;
    if (!b || !c || !c->fix_rule_id[0] || c->rule_premise_count <= 0) return 0;

    memset(&r, 0, sizeof(r));
    snprintf(r.rule_id, sizeof(r.rule_id), "%s", c->fix_rule_id);
    memcpy(r.premises, c->rule_premises, sizeof(r.premises));
    memcpy(r.premise_polarity, c->rule_premise_polarity, sizeof(r.premise_polarity));
    r.premise_count = c->rule_premise_count;
    memcpy(r.conclusion, c->rule_conclusion, sizeof(r.conclusion));
    r.conclusion_polarity = c->rule_conclusion_polarity;
    snprintf(r.origin, sizeof(r.origin), "learned:train/%s", c->case_id);
    r.verified_count = c->is_positive ? 50 : 100;
    r.active = 1;

    /* 类型推导：签名决定变量的论元类型约束；自相矛盾的规则直接判死。
     * 必须在"就地重写"之前算，否则重写进来的新规则会绕过类型检查。 */
    engine_rule_typecheck(b, &r);
    if (r.type_conflict)
        printf("[训练][类型] %s 永不触发：%s\n", r.rule_id, r.type_note);
    else if (r.var_type[0] != TYPE_ANY || r.var_type[1] != TYPE_ANY ||
             r.var_type[2] != TYPE_ANY || r.var_type[3] != TYPE_ANY)
        printf("  规则 %s 的类型约束：X:%s Y:%s Z:%s W:%s\n", r.rule_id,
               engine_type_name(r.var_type[0]), engine_type_name(r.var_type[1]),
               engine_type_name(r.var_type[2]), engine_type_name(r.var_type[3]));

    for (i = 0; i < b->rule_count; i++)
        if (strcmp(b->rules[i].rule_id, r.rule_id) == 0) { slot = &b->rules[i]; break; }

    if (slot) {
        /* 重写时只保住"实战计数"这一个账本；verified 必须按本轮授课重置——
         * 它是决策量（影响触发优先级与单证据抑制），随手累加会把证伪实验
         * 的回合计错，rigor 那套 C05-C10 立刻判定不符。 */
        int keep_support = slot->support_count;
        *slot = r;
        slot->support_count = keep_support;
        /* 规则内容换了，枚举进度和规则索引都必须作废：
         * 首前提的谓词可能变了，桶还指着旧谓词就会漏触发。 */
        slot->enum_valid = 0;
        slot->enum_finished = 0;
        b->idx_rule_n = -1;
        printf("  规则 %s 已存在，按本轮授课内容重写（不并列）\n", r.rule_id);
        return 1;
    }

    if (guard_rule(b, &r) == 1) {
        r.active = 0;
        printf("[训练][门禁] %s 与元规则冲突，规则已禁用（经验仍记录）\n", r.rule_id);
    }
    if (b->rule_count >= AIC_RULE_CAP) {
        fprintf(stderr, "[训练] 规则库已满，%s 未写入\n", r.rule_id);
        return 0;
    }
    b->rules[b->rule_count++] = r;
    printf("  规则 %s 已加载（%s）\n", r.rule_id,
           r.type_conflict ? "签名矛盾，不触发" : (r.active ? "生效" : "禁用"));
    return 1;
}

/* 判定后：把已验证的规则固化到冷记忆（Git） */
static void case_commit_rule(Brain *b, const TrainCase *c)
{
    char body[512];
    if (!b || !c || !c->fix_rule_id[0]) return;
    if (!c->is_positive) {
        const char *why = c->correct_chain[0] ? c->correct_chain : c->fix_plan;
        snprintf(body, sizeof(body), "错误修正：%.460s", why[0] ? why : c->case_id);
        git_store_commit_rule(b, "cold_repo", c->fix_rule_id, body);
        if (c->case_id[0]) git_store_tag_error("cold_repo", c->case_id);
        return;
    }
    /* 正向案例不写 FIX= 是常态——规则本身就是内容。
     * 传 NULL 让落盘层用 nlg 现生成「铭曰 / 白文」，绝不留空白标题。 */
    git_store_commit_rule(b, "cold_repo", c->fix_rule_id, NULL);
}

/* 读取一行 key=value，返回 0=有效，1=空行，2=注释，-1=格式错误 */
static int split_kv(char *line, char **key, char **val)
{
    char *eq;
    trim(line);
    if (line[0] == '\0') return 1;
    if (line[0] == '#') return 2;
    eq = strchr(line, '=');
    if (!eq) return -1;
    *eq = '\0';
    *key = line;
    *val = eq + 1;
    trim(*key);
    trim(*val);
    return 0;
}

int train_parse_stream(Brain *b, FILE *fp, TrainCase *cases, int cap)
{
    char line[TRAIN_LINE_CAP];
    /* 首个 CASE 之前的 DECL/SIG 也要有合法溯源，否则会被门禁当成空溯源拒写 */
    char origin[192] = "train:preamble";
    TrainCase *cur = NULL;
    int count = 0, have = 0;
    int lineno = 0;

    if (!b || !fp || !cases || cap <= 0) return -1;

    while (fgets(line, sizeof(line), fp)) {
        char *key, *val;
        int rc;
        lineno++;
        rc = split_kv(line, &key, &val);
        if (rc == 1 || rc == 2) continue;
        if (rc < 0) {
            fprintf(stderr, "[训练] 第%d行格式错误（缺少 =）: %s\n", lineno, line);
            continue;
        }

        if (strcmp(key, "CASE") == 0) {
            cur = NULL;
            have = 0;
            if (count >= cap) {
                fprintf(stderr, "[训练] 案例数超过上限 %d，后续忽略\n", cap);
                continue;
            }
            cur = &cases[count++];
            case_reset(cur);
            snprintf(cur->case_id, sizeof(cur->case_id), "%s", val);
            snprintf(origin, sizeof(origin), "train:%s", cur->case_id);
            have = 1;
            continue;
        }

        /* 类型声明是文件级知识，不隶属于某个案例，必须允许写在首个 CASE 之前 */
        if (strcmp(key, "DECL") == 0) {
            apply_decl(b, val, origin);
            continue;
        }
        if (strcmp(key, "SIG") == 0) {
            apply_sig(b, val, origin);
            continue;
        }

        if (!cur) {
            fprintf(stderr, "[训练] 第%d行出现在 CASE 之前，已忽略: %s\n", lineno, key);
            continue;
        }

        if (strcmp(key, "TYPE") == 0) {
            cur->is_positive = (strcmp(val, "positive") == 0) ? 1 : 0;
        } else if (strcmp(key, "FACT") == 0) {
            if (case_add_fact(cur, b, val, origin) != 0)
                fprintf(stderr, "[训练] %s 的 FACT 无法解析: %s\n", cur->case_id, val);
        } else if (strcmp(key, "EXPECT") == 0) {
            if (parse_triple(b, val, cur->expect, origin) != 0)
                fprintf(stderr, "[训练] %s 的 EXPECT 无法解析: %s\n", cur->case_id, val);
        } else if (strcmp(key, "INFER") == 0) {
            cur->should_infer = (strcmp(val, "1") == 0 || strcmp(val, "true") == 0) ? 1 : 0;
        } else if (strcmp(key, "EXPECT_TYPERR") == 0) {
            cur->expect_typerr = atoi(val);
        } else if (strcmp(key, "REASON") == 0) {
            snprintf(cur->wrong_reason, sizeof(cur->wrong_reason), "%s", val);
        } else if (strcmp(key, "FLAW") == 0) {
            snprintf(cur->logical_flaw, sizeof(cur->logical_flaw), "%s", val);
        } else if (strcmp(key, "FIX") == 0) {
            snprintf(cur->fix_plan, sizeof(cur->fix_plan), "%s", val);
        } else if (strcmp(key, "CHAIN") == 0) {
            snprintf(cur->correct_chain, sizeof(cur->correct_chain), "%s", val);
        } else if (strcmp(key, "FIX_RULE") == 0 || strcmp(key, "RULE_ID") == 0) {
            snprintf(cur->fix_rule_id, sizeof(cur->fix_rule_id), "%s", val);
        } else if (strcmp(key, "RULE_PREMISE") == 0) {
            int pol = 1;
            char buf[512];
            snprintf(buf, sizeof(buf), "%s", val);
            /* "!" 前缀 = 否定前提（除非…不成立），只匹配被显式判假的事实 */
            if (buf[0] == '!') {
                pol = -1;
                memmove(buf, buf + 1, strlen(buf));
            }
            if (cur->rule_premise_count < TRAIN_RULE_PREMISE_CAP &&
                parse_triple(b, buf, cur->rule_premises[cur->rule_premise_count], origin) == 0) {
                cur->rule_premise_polarity[cur->rule_premise_count] = pol;
                cur->rule_premise_count++;
            } else {
                fprintf(stderr, "[训练] %s 的 RULE_PREMISE 无法解析: %s\n", cur->case_id, val);
            }
        } else if (strcmp(key, "GENERALIZE") == 0) {
            cur->generalize = (strcmp(val, "1") == 0 || strcmp(val, "true") == 0) ? 1 : 0;
        } else if (strcmp(key, "REFUTE") == 0) {
            if (cur->refute_count < 4)
                snprintf(cur->refute[cur->refute_count++], 32, "%s", val);
            else
                fprintf(stderr, "[训练] %s 的 REFUTE 超过 4 条，已忽略: %s\n", cur->case_id, val);
        } else if (strcmp(key, "RULE_CONCLUSION") == 0) {
            if (parse_triple(b, val, cur->rule_conclusion, origin) != 0)
                fprintf(stderr, "[训练] %s 的 RULE_CONCLUSION 无法解析: %s\n", cur->case_id, val);
        } else if (strcmp(key, "RULE_POLARITY") == 0) {
            cur->rule_conclusion_polarity = (strcmp(val, "-1") == 0) ? -1 : 1;
        } else {
            fprintf(stderr, "[训练] 未知字段 %s（第%d行），已忽略\n", key, lineno);
        }
    }

    (void)have;
    return count;
}

int train_parse_file(Brain *b, const char *path, TrainCase *cases, int cap)
{
    FILE *fp;
    int n;
    if (!b || !path || !cases || cap <= 0) return -1;
    fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "[训练] 无法打开案例文件: %s\n", path);
        return -1;
    }
    n = train_parse_stream(b, fp, cases, cap);
    fclose(fp);
    return n;
}

int train_run_case(Brain *b, const TrainCase *c)
{
    char origin[192];
    char compressed[512];
    int i, got, ok;
    int rejects_before;

    if (!b || !c) return -1;
    snprintf(origin, sizeof(origin), "train:%s", c->case_id);

    printf("\n--- 案例 %s [%s] ---\n", c->case_id,
           c->is_positive ? "正向固化" : "反向纠错");

    /* 先加载规则，使外部知识参与本轮推理 */
    case_load_rule(b, c);

    rejects_before = b->type_rejects;
    for (i = 0; i < c->fact_count; i++) {
        if (engine_fact_assert(b, c->facts[i], c->polarities[i], -1, origin) != 0 &&
            b->type_rejects > rejects_before) {
            char why[192];
            if (engine_type_violation(b, c->facts[i], why, sizeof(why)))
                printf("  [类型] 事实被拒：%s\n", why);
        }
    }
    {
        clock_t _t0 = clock();
        engine_think(b, 32);
        g_think_ticks += clock() - _t0;
    }

    got = engine_fact_exists(b, c->expect, c->expect_polarity) ? 1 : 0;
    ok = (got == c->should_infer);
    printf("  预期=%s 实际=%s -> %s\n",
           c->should_infer ? "应推出" : "应抑制",
           got ? "已推出" : "未推出",
           ok ? "判定一致" : "判定不符");
    if (!got && b->type_rejects > rejects_before)
        printf("  （本案例有 %d 条事实因论元类型不符被拒写入，故结论无从推出）\n",
               b->type_rejects - rejects_before);

    /* 类型拒写入次数也是可断言的：它把"在写入层被挡"和"在合一层就被挡"区分开。
     * 若只检查结论没出现，两种拦截方式看起来一样，测不出真正的检查点在哪。 */
    if (c->expect_typerr >= 0) {
        int delta = b->type_rejects - rejects_before;
        int tok = (delta == c->expect_typerr);
        printf("  类型拒绝=%d（期望 %d）-> %s\n", delta, c->expect_typerr,
               tok ? "一致" : "不符");
        if (!tok) ok = 0;
    }

    if (!c->is_positive) {
        /* 反向案例：无论结果如何，都沉淀四字段错误经验 */
        memory_record_error(b, c->case_id, c->wrong_reason, c->logical_flaw,
                            c->fix_plan, c->correct_chain);
        printf("  错误经验已记录: 原因/漏洞/修正/正确链路\n");
        if (!ok)
            printf("  [警告] 门禁未按预期抑制结论，该案例需复核\n");
    } else if (!ok) {
        printf("  [警告] 正向案例未能推出预期结论，规则未固化\n");
    }

    /* 证伪先于确认：被点名的规则先挨削，再谈候选晋升 */
    for (i = 0; i < c->refute_count; i++)
        engine_refute(b, c->refute[i], c->case_id,
                      c->logical_flaw[0] ? c->logical_flaw : "反例证伪");

    /* 自举：从成功轨迹归纳候选、确认晋升，或从错误四字段抽象修正候选 */
    engine_bootstrap(b, c, ok);

    /* 判定一致才固化规则到冷记忆，避免把错误结论写进去 */
    if (ok) case_commit_rule(b, c);

    memory_log_step(b, c->correct_chain[0] ? c->correct_chain : c->case_id,
                    compressed, sizeof(compressed));
    return ok ? 0 : 1;
}

int train_run(Brain *b, TrainCase *cases, int count)
{
    int i, mismatch = 0;
    if (!b || !cases || count <= 0) return -1;
    /* 先把全部签名应用到已加载的规则上（含冷记忆回载的旧规则） */
    engine_retype_all(b);
    /* 实战计数按"本轮真实案例"重新统计：冷记忆里存的是上一轮的账，
     * 不清零的话，同一份源码训练两次就会把数字翻倍——那就成了刷数据。 */
    for (i = 0; i < b->rule_count; i++) b->rules[i].support_count = 0;
    printf("\n========== 开始外部案例训练（共 %d 例）==========\n", count);
    for (i = 0; i < count; i++) {
        if (train_run_case(b, &cases[i]) != 0) mismatch++;
    }
    printf("\n========== 训练完成 ==========\n");
    printf("案例=%d 判定不符=%d 事实=%d 规则=%d(生效%d) 错误案例=%d 冲突=%d\n",
           count, mismatch, b->fact_count, b->rule_count,
           engine_active_rule_count(b), b->error_count, b->conflicts);
    /* 训练期新增的规则也可能带签名矛盾，这里统一复核一遍计数 */
    b->type_conflicts = 0;
    for (i = 0; i < b->rule_count; i++)
        if (b->rules[i].type_conflict) b->type_conflicts++;
    printf("类型：拒绝事实=%d 签名矛盾规则=%d\n", b->type_rejects, b->type_conflicts);
    printf("收敛：拦截同构候选=%d 条（阈值 %d 次实证）\n",
           b->converged_blocked, engine_converge_n());
    printf("[计时] 其中推理 engine_think 累计 %.2f 秒\n",
           (double)g_think_ticks / CLOCKS_PER_SEC);
    {
        /* 类型系统的真实暴露面：有多少论元因为"类型未知"被放行。
         * 这是"未知不设防"的代价，必须报出来，不能只报拦下了多少。 */
        int i2, any1 = 0, any2 = 0;
        for (i2 = 0; i2 < b->fact_count; i2++) {
            int t1 = engine_sym_type(b, b->facts[i2].tri[0]);
            int t2 = b->facts[i2].tri[2] > 0 ? engine_sym_type(b, b->facts[i2].tri[2]) : TYPE_ANY;
            if (t1 == TYPE_ANY) any1++;
            if (t2 == TYPE_ANY) any2++;
        }
        printf("类型暴露面：%d 条事实中，主语类型未知 %d 条、宾语类型未知 %d 条（一律放行）\n",
               b->fact_count, any1, any2);
    }
    {
        int shown = 0;
        printf("法则实战计数（在真实案例上成功推出结论的次数）：\n");
        for (i = 0; i < b->rule_count && shown < 10; i++) {
            const Rule *r = &b->rules[i];
            if (r->support_count <= 0) continue;
            printf("  %-18s support=%-6d verified=%-4d refuted=%d\n",
                   r->rule_id, r->support_count, r->verified_count, r->refute_count);
            shown++;
        }
        if (shown == 0) printf("  （本轮没有规则真正跑通）\n");
    }
    /* 实战计数要等全部案例跑完才定型：规则是在第一个用到它的案例上落盘的，
     * 那时 support 还只有 1。训练收口时再落一次，冷记忆里才是真实账本。 */
    for (i = 0; i < b->rule_count; i++)
        if (b->rules[i].support_count > 0)
            git_store_commit_rule(b, "cold_repo", b->rules[i].rule_id, NULL);
    return mismatch;
}
