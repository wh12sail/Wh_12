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
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ==================== 索引层 ====================
 *
 * 动机（实测）：fs/ 与 mm/ 各 500 个文件收割出 4230 个案例、上万条事实后，
 * 前向链接一步要 O(规则 × 事实) —— 每层前提都从 facts[0] 扫到 facts[n-1]，
 * 合一成功一条就要扫完整张表。全量训练十分钟都跑不完。
 *
 * 这里加的是"目录"，不是"权重"：三张表只回答"谁可能匹配"，
 * 是否真的匹配仍然由 match_premise_at 的合一与类型检查裁决，
 * 逻辑与结果一个字都没改（回归测试九套 0 不符即为证）。
 */
static unsigned long g_prof_matches, g_prof_scans, g_prof_exists, g_prof_binds;

/* 对照开关：AIC_LEGACY=1 时退回"全表扫描 + 每条结论重扫全部规则"的老路，
 * 只为把优化前后的耗时放在同一台机器、同一份数据上量出来。 */
/* 收敛阈值。默认 AIC_CONVERGENCE_THRESHOLD；环境变量只为做对照实验
 * （关掉阈值看候选会不会又被收进来），不是给推理用的旋钮。 */
int engine_converge_n(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("AIC_CONVERGE_N");
        cached = e ? atoi(e) : AIC_CONVERGENCE_THRESHOLD;
        if (cached < 0) cached = 0;
    }
    return cached;
}

int engine_legacy_mode(void)
{
    static int cached = -1;
    if (cached < 0) cached = getenv("AIC_LEGACY") ? 1 : 0;
    return cached;
}

void engine_prof_reset(void) { g_prof_matches = g_prof_scans = g_prof_exists = g_prof_binds = 0; }
void engine_prof_report(void)
{
    printf("[压测] 合一尝试=%lu 事实扫描=%lu 存在性判定=%lu 变量绑定=%lu\n",
           g_prof_matches, g_prof_scans, g_prof_exists, g_prof_binds);
}

static unsigned tri_hash(const int t[3])
{
    unsigned h = 2166136261u;
    h = (h ^ (unsigned)t[0]) * 16777619u;
    h = (h ^ (unsigned)t[1]) * 16777619u;
    h = (h ^ (unsigned)t[2]) * 16777619u;
    return h & (AIC_CONCL_BUCKETS - 1u);
}

/* 向量追加：摊还 O(1)。事实下标天然递增，所以桶内永远有序。 */
static void vec_push(IdxVec *v, int x)
{
    if (v->n >= v->cap) {
        int nc = v->cap ? v->cap * 2 : 8;
        int *nd = (int *)realloc(v->d, sizeof(int) * (size_t)nc);
        if (!nd) return;
        v->d = nd;
        v->cap = nc;
    }
    v->d[v->n++] = x;
}

/* 二分找第一个 >= key 的位置：续接枚举靠它跳过已枚举过的前缀 */
static int vec_lower_bound(const IdxVec *v, int key)
{
    int lo = 0, hi = v->n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (v->d[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

int engine_index_init(Brain *b)
{
    int i;
    if (!b) return -1;
    if (b->pred_vec) return 0;
    b->pred_vec = (IdxVec *)calloc((size_t)AIC_SYMBOL_CAP, sizeof(IdxVec));
    b->pred_rule_head = (int *)malloc(sizeof(int) * AIC_SYMBOL_CAP);
    b->pred_rule_next = (int *)malloc(sizeof(int) * AIC_RULE_CAP);
    b->concl_head    = (int *)malloc(sizeof(int) * AIC_CONCL_BUCKETS);
    b->concl_next    = (int *)malloc(sizeof(int) * AIC_FACT_CAP);
    b->pair_head     = (int *)malloc(sizeof(int) * AIC_PAIR_BUCKETS);
    b->pair_next     = (int *)malloc(sizeof(int) * AIC_FACT_CAP);
    b->sym_head      = (int *)malloc(sizeof(int) * AIC_SYM_BUCKETS);
    b->sym_next      = (int *)malloc(sizeof(int) * AIC_SYMBOL_CAP);
    if (!b->pred_vec || !b->pred_rule_head || !b->pred_rule_next ||
        !b->concl_head || !b->concl_next || !b->pair_head || !b->pair_next ||
        !b->sym_head || !b->sym_next) {
        engine_index_free(b);
        return -1;
    }
    for (i = 0; i < AIC_SYMBOL_CAP; i++) b->pred_rule_head[i] = -1;
    for (i = 0; i < AIC_RULE_CAP; i++) b->pred_rule_next[i] = -1;
    for (i = 0; i < AIC_CONCL_BUCKETS; i++) b->concl_head[i] = -1;
    for (i = 0; i < AIC_PAIR_BUCKETS; i++) b->pair_head[i] = -1;
    for (i = 0; i < AIC_SYM_BUCKETS; i++) b->sym_head[i] = -1;
    b->idx_fact_n = 0;
    b->idx_rule_n = 0;
    b->idx_dirty = 0;
    b->fact_epoch = 1;
    return 0;
}

void engine_index_free(Brain *b)
{
    int i;
    if (!b) return;
    if (b->pred_vec) {
        for (i = 0; i < AIC_SYMBOL_CAP; i++) free(b->pred_vec[i].d);
        free(b->pred_vec);
        b->pred_vec = NULL;
    }
    free(b->pred_rule_head); b->pred_rule_head = NULL;
    free(b->pred_rule_next); b->pred_rule_next = NULL;
    free(b->concl_head);     b->concl_head = NULL;
    free(b->concl_next);     b->concl_next = NULL;
    free(b->pair_head);      b->pair_head = NULL;
    free(b->pair_next);      b->pair_next = NULL;
    free(b->sym_head);       b->sym_head = NULL;
    free(b->sym_next);       b->sym_next = NULL;
}

static unsigned pair_hash(int pred, int subj)
{
    return (unsigned)((unsigned)pred * 2654435761u ^ (unsigned)subj * 40503u) & (AIC_PAIR_BUCKETS - 1u);
}

static void index_add_fact(Brain *b, int fi)
{
    int pred = b->facts[fi].tri[1];
    int subj = b->facts[fi].tri[0];
    unsigned h = tri_hash(b->facts[fi].tri);
    if (pred > 0 && pred <= b->symbol_count) {
        vec_push(&b->pred_vec[pred], fi);
        if (subj > 0) {
            unsigned ph = pair_hash(pred, subj);
            b->pair_next[fi] = b->pair_head[ph];
            b->pair_head[ph] = fi;
        }
    }
    b->concl_next[fi] = b->concl_head[h];
    b->concl_head[h] = fi;
}

static void index_rebuild_facts(Brain *b)
{
    int i;
    for (i = 0; i < AIC_SYMBOL_CAP; i++) b->pred_vec[i].n = 0;
    for (i = 0; i < AIC_CONCL_BUCKETS; i++) b->concl_head[i] = -1;
    for (i = 0; i < AIC_PAIR_BUCKETS; i++) b->pair_head[i] = -1;
    for (i = 0; i < b->fact_count; i++) index_add_fact(b, i);
    b->idx_fact_n = b->fact_count;
    b->idx_dirty = 0;
}

static void index_rebuild_rules(Brain *b)
{
    int i;
    for (i = 0; i < AIC_SYMBOL_CAP; i++) b->pred_rule_head[i] = -1;
    for (i = 0; i < AIC_RULE_CAP; i++) b->pred_rule_next[i] = -1;
    for (i = 0; i < b->rule_count; i++) {
        int pred = b->rules[i].premises[0][1];
        if (pred > 0 && pred <= b->symbol_count) {
            b->pred_rule_next[i] = b->pred_rule_head[pred];
            b->pred_rule_head[pred] = i;
        }
    }
    b->idx_rule_n = b->rule_count;
}

/* 增量同步：事实只增不减时是 O(新增数)，规则数变了就整表重建（O(规则数)）。 */
int engine_index_sync(Brain *b)
{
    int i;
    if (!b) return -1;
    if (engine_legacy_mode()) return 0;   /* 对照模式下不建任何索引 */
    if (!b->pred_vec && engine_index_init(b) != 0) return -1;
    if (b->idx_dirty || b->fact_count < b->idx_fact_n) {
        index_rebuild_facts(b);
    } else {
        for (i = b->idx_fact_n; i < b->fact_count; i++) index_add_fact(b, i);
        b->idx_fact_n = b->fact_count;
    }
    if (b->fact_type_stale) {
        for (i = 0; i < b->fact_count; i++)
            b->facts[i].ty_checked = 0;
        b->fact_type_stale = 0;
    }
    if (b->idx_rule_n != b->rule_count) index_rebuild_rules(b);
    return 0;
}

/* ==================== 符号表 ==================== */
static unsigned text_hash(const char *s)
{
    unsigned h = 2166136261u;
    while (*s) { h = (h ^ (unsigned char)*s++) * 16777619u; }
    return h & (AIC_SYM_BUCKETS - 1u);
}

int engine_sym_find(const Brain *b, const char *text)
{
    int i;
    if (!b || !text) return -1;
    if (b->sym_head) {
        for (i = b->sym_head[text_hash(text)]; i >= 0; i = b->sym_next[i])
            if (strcmp(b->symbols[i].text, text) == 0) return b->symbols[i].id;
        return -1;
    }
    for (i = 0; i < b->symbol_count; i++)
        if (strcmp(b->symbols[i].text, text) == 0) return b->symbols[i].id;
    return -1;
}

int engine_sym_intern(Brain *b, const char *text, int type, const char *origin)
{
    Symbol *s;
    int found;
    if (!b || !text) return -1;
    if (guard_check_origin(origin) != 0) {
        b->rejected_writes++;
        return -1;
    }
    found = engine_sym_find(b, text);
    if (found > 0) return found;
    if (b->symbol_count >= AIC_SYMBOL_CAP) return -1;

    s = &b->symbols[b->symbol_count];
    s->id = b->symbol_count + 1;
    s->type = type;
    /* 实体的域类型先按名字猜；谓词留给签名表，猜出来的类型不参与判定 */
    s->dtype = (type == 2) ? TYPE_ANY : engine_type_infer(text);
    s->arg1_type = TYPE_ANY;
    s->arg2_type = TYPE_ANY;
    snprintf(s->text, sizeof(s->text), "%s", text);
    snprintf(s->origin, sizeof(s->origin), "%s", origin);
    s->created_at = time(NULL);
    b->symbol_count++;
    if (b->sym_head) {
        unsigned h = text_hash(text);
        b->sym_next[b->symbol_count - 1] = b->sym_head[h];
        b->sym_head[h] = b->symbol_count - 1;
    }
    return s->id;
}

const char *engine_sym_text(const Brain *b, int id)
{
    if (!b || id <= 0 || id > b->symbol_count) return "?";
    return b->symbols[id - 1].text;
}

/* ==================== 工作记忆 ==================== */
int engine_fact_exists(const Brain *b, const int tri[3], int polarity)
{
    int i;
    if (!b || !tri) return 0;
    g_prof_exists++;
    /* 有索引就走哈希桶；未入桶的尾巴（刚写入、还没 sync）补一段线性扫描，
     * 宁可多扫几条，也不许因为索引滞后而漏判"事实已存在"。 */
    if (b->concl_head) {
        unsigned h = tri_hash(tri);
        for (i = b->concl_head[h]; i >= 0; i = b->concl_next[i]) {
            const Fact *f = &b->facts[i];
            if (f->polarity == polarity &&
                f->tri[0] == tri[0] && f->tri[1] == tri[1] && f->tri[2] == tri[2])
                return 1;
            g_prof_scans++;
        }
        for (i = b->idx_fact_n; i < b->fact_count; i++) {
            const Fact *f = &b->facts[i];
            if (f->polarity == polarity &&
                f->tri[0] == tri[0] && f->tri[1] == tri[1] && f->tri[2] == tri[2])
                return 1;
            g_prof_scans++;
        }
        return 0;
    }
    for (i = 0; i < b->fact_count; i++) {
        const Fact *f = &b->facts[i];
        if (f->polarity == polarity &&
            f->tri[0] == tri[0] && f->tri[1] == tri[1] && f->tri[2] == tri[2])
            return 1;
        g_prof_scans++;
    }
    return 0;
}

/* 同一命题的冲突/类型拒绝只记一次账：否则每轮推理重试都会把计数器刷成噪声 */
static int note_recorded(const Brain *b, const int tri[3], const char *tag)
{
    int i;
    for (i = 0; i < b->trace_count; i++) {
        const TraceStep *t = &b->trace[i];
        if (!strstr(t->note, tag)) continue;
        if (t->conclusion[0] == tri[0] && t->conclusion[1] == tri[1] &&
            t->conclusion[2] == tri[2]) return 1;
    }
    return 0;
}

static int conflict_recorded(const Brain *b, const int tri[3])
{
    return note_recorded(b, tri, "冲突");
}

int engine_fact_assert(Brain *b, const int tri[3], int polarity,
                       int origin_rule, const char *origin)
{
    Fact tmp;
    Fact *f;
    int opp = -polarity;
    char why[192];
    if (!b || !tri) return -1;
    memset(&tmp, 0, sizeof(tmp));
    tmp.tri[0] = tri[0]; tmp.tri[1] = tri[1]; tmp.tri[2] = tri[2];
    tmp.polarity = polarity;
    tmp.origin_rule = origin_rule;
    snprintf(tmp.origin, sizeof(tmp.origin), "%s", origin ? origin : "");

    if (guard_fact(b, &tmp) != 0) {
        b->rejected_writes++;
        return -1;
    }

    /* 类型门禁：论元站错了位置，这条事实"连错都算不上"——不入库，只留痕。
     * 放在冲突检测之前：先判它有没有资格成为一条命题，再谈它与谁矛盾。 */
    if (engine_type_violation(b, tri, why, sizeof(why))) {
        if (note_recorded(b, tri, "类型不符")) return -1;   /* 同一命题只记一次账 */
        b->type_rejects++;
        /* 轨迹里只留下简短标记；完整原因由调用方按需取（避免半截 UTF-8 字符） */
        engine_trace_add(b, origin_rule, tri, "类型不符:拒绝写入(论元签名冲突)");
        return -1;
    }

    if (engine_fact_exists(b, tri, polarity)) return 0;

    /* 矛盾检测：同一三元组正反并存即为真冲突，不能静默放行。
     * 消解原则——外部观察高于内部推理：推理产物让位，外部输入推翻旧的反向事实。 */
    if (engine_fact_exists(b, tri, opp)) {
        if (conflict_recorded(b, tri)) return -1;
        b->conflicts++;
        if (origin_rule >= 0) {
            engine_trace_add(b, origin_rule, tri, "冲突:与反向事实并存,推理结论被拒");
            return -1;
        }
        engine_fact_retract(b, tri, opp);
        engine_trace_add(b, -1, tri, "冲突消解:外部观察推翻反向旧事实");
    }
    if (b->fact_count >= AIC_FACT_CAP) return -1;

    f = &b->facts[b->fact_count++];
    *f = tmp;
    f->ty_checked = 1;      /* 刚过写入层，类型合法性已知 */
    f->ty_bad = 0;
    return 0;
}

int engine_fact_retract(Brain *b, const int tri[3], int polarity)
{
    int i;
    for (i = 0; i < b->fact_count; i++) {
        Fact *f = &b->facts[i];
        if (f->polarity == polarity &&
            f->tri[0] == tri[0] && f->tri[1] == tri[1] && f->tri[2] == tri[2]) {
            b->facts[i] = b->facts[b->fact_count - 1];
            b->fact_count--;
            /* 尾元素被搬到了 i 号位，桶里的下标全乱了：
             * 索引必须整表重建，所有规则的枚举进度一并作废。 */
            b->idx_dirty = 1;
            b->fact_epoch++;
            return 0;
        }
    }
    return -1;
}

static void trace_add_full(Brain *b, int rule_id, const int con[3],
                           int polarity, const int *bind, const char *note)
{
    TraceStep *t;
    int k;
    if (!b || b->trace_count >= AIC_TRACE_CAP) return;
    t = &b->trace[b->trace_count++];
    t->step = b->trace_count;
    t->fired_rule = rule_id;
    t->conclusion[0] = con[0];
    t->conclusion[1] = con[1];
    t->conclusion[2] = con[2];
    t->polarity = polarity;
    for (k = 0; k < AIC_BIND_CAP; k++) t->bind[k] = bind ? bind[k] : 0;
    snprintf(t->note, sizeof(t->note), "%s", note ? note : "");
}

void engine_trace_add_bound(Brain *b, int rule_id, const int con[3],
                            const int bind[AIC_BIND_CAP], const char *note)
{
    trace_add_full(b, rule_id, con, 1, bind, note);
}

void engine_trace_add(Brain *b, int rule_id, const int con[3], const char *note)
{
    trace_add_full(b, rule_id, con, 1, NULL, note);
}

/* ==================== 变量绑定 ==================== */
static int bind_value(int v, const int *bind)
{
    if (AIC_IS_VAR(v)) {
        int slot = AIC_VAR_SLOT(v);
        return (bind && slot < AIC_BIND_CAP) ? bind[slot] : 0;
    }
    return v;
}

/* 把单条事实按模式匹配到绑定；变量已绑定时必须一致。
 * 这里就是合一（unification）阶段，两道类型检查都在此落地：
 *   1) 事实本身必须符合谓词签名——签名后声明的旧事实也要过这一关；
 *   2) 变量带了类型约束时，绑上去的实体必须是那个类型，否则匹配失败。
 * 第 2 条是关键：猫被绑定到"源码"变量上时直接判失败，规则不触发。 */
static int match_premise_at(const Brain *b, const Rule *r, int pi,
                            int fact_index, int *bind)
{
    const Fact *f;
    int tmp[AIC_BIND_CAP], k, pol;

    if (!b || !r || !bind || pi < 0 || pi >= r->premise_count) return 0;
    if (fact_index < 0 || fact_index >= b->fact_count) return 0;
    g_prof_matches++;
    f = &b->facts[fact_index];
    pol = r->premise_polarity[pi] ? r->premise_polarity[pi] : 1;
    if (f->polarity != pol) return 0;

    /* 签名已定则判定结果固定，直接读缓存；未判定过（新填的事实）才现算 */
    if (!f->ty_checked) {
        Fact *fp = (Fact *)f;
        fp->ty_bad = (unsigned char)(engine_type_violation(b, f->tri, NULL, 0) ? 1 : 0);
        fp->ty_checked = 1;
    }
    if (f->ty_bad) return 0;

    for (k = 0; k < AIC_BIND_CAP; k++) tmp[k] = bind[k];
    for (k = 0; k < 3; k++) {
        int want = r->premises[pi][k], got = f->tri[k];
        if (AIC_IS_VAR(want)) {
            int slot = AIC_VAR_SLOT(want);
            if (slot < 0 || slot >= AIC_BIND_CAP) return 0;
            if (tmp[slot] > 0) {
                if (tmp[slot] != got) return 0;
            } else {
                /* 变量类型约束：不符即判匹配失败，绝不"先绑上再说" */
                if (!engine_type_compatible(r->var_type[slot],
                                            engine_sym_type(b, got)))
                    return 0;
                tmp[slot] = got;
            }
        } else if (want != AIC_WILDCARD && want != got) {
            return 0;
        }
    }
    for (k = 0; k < AIC_BIND_CAP; k++) bind[k] = tmp[k];
    return 1;
}

/* 完备解枚举器（里程表式回溯）。
 *
 * 旧实现只对第一个前提枚举事实，其余前提取"第一条命中"，命中即定——
 * 一旦后续前提不成立，不会回头换一条候选，于是多前提规则会漏解。
 * 这里把每个前提选中的事实下标存进 choice[]，逐层推进；某层穷尽就回退
 * 上一层换下一条事实，因此能枚举出全部合法绑定组合。
 *
 * 第六步：本层不再从 facts[0] 扫起，而是走"谓词 -> 事实"桶。
 * 桶按事实下标升序，所以 choice[p]+1 的单向前进语义完全不变——
 * 只是把"扫一万七千条找三条"换成"直接翻那三条的目录"。
 */
static int rule_next_solution(Brain *b, const Rule *r, EnumState *st, int *bind)
{
    int p, k;
    int *choice;
    if (!b || !r || !st || !bind || r->premise_count <= 0) return 0;
    engine_index_sync(b);
    choice = st->choice;

    /* started=0 表示新一轮从头下降；否则从最深层继续回溯 */
    p = st->started ? (r->premise_count - 1) : 0;
    st->started = 1;

    while (p >= 0) {
        int start = choice[p] + 1;
        int found = -1;
        int pred = r->premises[p][1];
        int fixed_subj = 0;

        /* 增量模式：这一层只准用"上次枚举完之后"才出现的事实 */
        if (p == st->layer && start < st->base) start = st->base;

        for (k = 0; k < AIC_BIND_CAP; k++) bind[k] = 0;
        for (k = 0; k < p; k++) {
            if (!match_premise_at(b, r, k, choice[k], bind)) {
                found = -2;      /* 上层选择已失效，直接回退 */
                break;
            }
        }
        if (found == -2) {
            choice[p] = -1;
            p--;
            continue;
        }

        /* 主语钉死与否，必须在上层前提重新匹配完之后才知道——
         * 绑定是这一轮才重建的，提前读只会读到上一轮的残留值。 */
        if (r->premises[p][0] > 0) fixed_subj = r->premises[p][0];
        else if (AIC_IS_VAR(r->premises[p][0])) {
            int ss = AIC_VAR_SLOT(r->premises[p][0]);
            if (ss >= 0 && ss < AIC_BIND_CAP && bind[ss] > 0) fixed_subj = bind[ss];
        }

        if (pred > 0 && pred <= b->symbol_count && b->pair_head && fixed_subj > 0) {
            /* 主语已钉死：直接走 (谓词,主语) 桶。
             * 这一段是 509×509 变成 509×1 的地方——多前提规则的第二层
             * 通常要求"同一个 X 满足另一条件"，主语一绑就没有别的可能。 */
            unsigned ph = pair_hash(pred, fixed_subj);
            int f;
            for (f = b->pair_head[ph]; f >= 0; f = b->pair_next[f]) {
                const Fact *ff = &b->facts[f];
                if (f < start || ff->tri[1] != pred || ff->tri[0] != fixed_subj) continue;
                g_prof_scans++;
                if (match_premise_at(b, r, p, f, bind)) {
                    if (found < 0 || f < found) found = f;   /* 保持下标单调，回溯才不漏解 */
                }
            }
        } else if (pred > 0 && pred <= b->symbol_count && b->pred_vec) {
            /* 谓词确定、主语未定：桶内二分定位到 start，只从那里往后扫。
             * 续接枚举时 start 往往已经很靠后，二分 O(log n) 就位，
             * 不必像链表那样从头一条条走过去。 */
            IdxVec *v = &b->pred_vec[pred];
            int bi = vec_lower_bound(v, start);
            for (; bi < v->n; bi++) {
                int f = v->d[bi];
                g_prof_scans++;
                if (match_premise_at(b, r, p, f, bind)) { found = f; break; }
            }
        } else {
            /* 谓词位是变量或通配：无从索引，老实全表扫 */
            for (; start < b->fact_count; start++) {
                g_prof_scans++;
                if (match_premise_at(b, r, p, start, bind)) { found = start; break; }
            }
        }
        if (found < 0) {         /* 本层无可用事实：回退 */
            choice[p] = -1;
            p--;
            continue;
        }
        choice[p] = found;
        p++;
        if (p >= r->premise_count) return 1;
    }
    return 0;
}

static int rule_has_support(Brain *b, const Rule *r)
{
    EnumState st;
    int bind[AIC_BIND_CAP];
    memset(&st, 0, sizeof(st));
    memset(st.choice, 0xff, sizeof(st.choice));
    st.layer = -1;
    memset(bind, 0, sizeof(bind));
    return rule_next_solution(b, r, &st, bind);
}

static void resolve_tri(const int pat[3], const int *bind, int out[3])
{
    int k;
    for (k = 0; k < 3; k++) out[k] = bind_value(pat[k], bind);
    for (k = 0; k < 3; k++) if (out[k] <= 0) out[k] = AIC_WILDCARD;
}

/* ==================== 防自毁守卫 ==================== */
static int guard_single_evidence(Brain *b, const int con[3])
{
    int s_hash = engine_sym_find(b, "哈希一致");
    int s_entity = engine_sym_find(b, "实体一致");
    int s_same = engine_sym_find(b, "同源");
    int i, has_hash = 0, has_entity = 0;
    if (s_hash < 1 || s_entity < 1 || s_same < 1) return 0;
    if (con[1] != s_same) return 0;
    /* 每条候选结论都要问一次"库里有没有哈希一致/实体一致"。
     * 旧写法每次都扫全表，事实破万后这一步单独就能吃掉大半时间；
     * 索引层已有"谓词 -> 事实"的桶，桶非空即存在，O(1) 就能答。 */
    if (b->pred_vec && s_hash <= b->symbol_count && s_entity <= b->symbol_count) {
        return b->pred_vec[s_hash].n > 0 && b->pred_vec[s_entity].n == 0;
    }
    for (i = 0; i < b->fact_count; i++) {
        if (b->facts[i].tri[1] == s_hash) has_hash = 1;
        if (b->facts[i].tri[1] == s_entity) has_entity = 1;
    }
    return has_hash && !has_entity;
}

/* ==================== 真随机发散 ==================== */
static uint32_t true_random(void)
{
    uint32_t v = 0;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, &v, sizeof(v));
        close(fd);
        if (n == (ssize_t)sizeof(v)) return v;
    }
    return (uint32_t)time(NULL);
}

static void diverge(Brain *b)
{
    int s_unknown = engine_sym_find(b, "待验证");
    uint32_t r;
    int a, c, h[3];
    if (s_unknown < 1 || b->symbol_count < 3) return;
    r = true_random();
    a = 1 + (int)(r % (uint32_t)b->symbol_count);
    c = 1 + (int)((r >> 8) % (uint32_t)b->symbol_count);
    h[0] = a; h[1] = s_unknown; h[2] = c;
    if (!engine_fact_exists(b, h, 1)) {
        engine_fact_assert(b, h, 1, -1, "diverge:/dev/urandom");
        engine_trace_add(b, -1, h, "发散探索(真随机,不参与终判)");
    }
}

/* 饱和的规则只对"相关新事实"敏感。
 *
 * 一条规则的解，只由它各个前提谓词对应的事实决定。新增事实若谓词不在
 * 这条规则的前提里，它的解集一字不变——再跑一遍纯属白烧 CPU。
 * 这不是近似剪枝：谓词对不上，绑定组合就不可能多出一个，结论自然不会变。
 */
static int new_facts_relevant(const Brain *b, const Rule *r, int from)
{
    int i, p;
    for (i = from; i < b->fact_count; i++) {
        int pred = b->facts[i].tri[1];
        for (p = 0; p < r->premise_count; p++)
            if (r->premises[p][1] == pred) return 1;
    }
    return 0;
}

/* 一个绑定组合试推一次结论；推出返回 1。 */
static int derive_one(Brain *b, Rule *r, int ri, const int con[3], int *bind)
{
    int pol = r->conclusion_polarity;
    if (r->verified_count <= 0 && guard_single_evidence(b, con)) {
        trace_add_full(b, ri, con, pol, bind, "被元规则抑制(单一证据不终判)");
        return 0;
    }
    if (engine_fact_exists(b, con, pol)) return 0;
    if (engine_fact_assert(b, con, pol, ri, r->origin) == 0) {
        r->support_count++;
        trace_add_full(b, ri, con, pol, bind, "推出");
        return 1;
    }
    return 0;
}

/* ==================== 前向链接 ==================== */
int engine_forward_step(Brain *b)
{
    int order[AIC_RULE_CAP];
    int i, oi, progressed = 0;

    if (!b) return 0;
    if (engine_index_sync(b) != 0) return 0;

    for (i = 0; i < b->rule_count; i++) order[i] = i;

    /* 触发优先级：证据多者先（元规则优先），同证据数则更具体的先。
     * 具体优先（specificity）本身就是一种冲突消解：更特异的规则先占位，
     * 一般规则随后被"事实已存在"挡住，不会覆盖具体结论。 */
    for (i = 1; i < b->rule_count; i++) {
        int key = order[i], j = i - 1;
        while (j >= 0) {
            const Rule *a = &b->rules[order[j]];
            const Rule *c = &b->rules[key];
            int swap = 0;
            if (a->verified_count < c->verified_count) swap = 1;
            else if (a->verified_count == c->verified_count &&
                     a->premise_count < c->premise_count) swap = 1;
            else if (a->verified_count == c->verified_count &&
                     a->premise_count == c->premise_count &&
                     a->refute_count > c->refute_count) swap = 1;
            if (!swap) break;
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }

    for (oi = 0; oi < b->rule_count; oi++) {
        Rule *r = &b->rules[order[oi]];
        int *bind;
        int con[3];
        int L, base_end;
        if (!r->active) continue;
        if (r->premise_count <= 0) continue;
        /* 签名自相矛盾的规则静态可判为死规则，不必跑合一 */
        if (r->type_conflict) continue;

        /* 事实库发生过回撤/清空，旧的枚举进度全部作废 */
        if (r->enum_valid && r->enum_epoch != b->fact_epoch) r->enum_valid = 0;

        /* 已饱和的规则：只看"上次检查之后"新增的事实里有没有它关心的谓词。
         * 没有就直接跳过——这一步砍掉的正是"每推出一条结论就把所有规则
         * 从头空跑一遍"的浪费。 */
        if (!engine_legacy_mode() && r->enum_finished &&
            !new_facts_relevant(b, r, r->enum_seen_n)) {
            r->enum_seen_n = b->fact_count;
            continue;
        }

        /* Arena 临时区：本轮绑定用完即弃，think 结束统一 reset */
        bind = (int *)arena_alloc(&b->arena, AIC_BIND_CAP * sizeof(int));
        if (!bind) return progressed;
        memset(bind, 0, AIC_BIND_CAP * sizeof(int));

        if (!engine_legacy_mode() && r->enum_finished) {
            /* 增量补算：新事实只有 [seen_n, fact_count) 这几条，
             * 任何新解必然至少有一层用到它们。逐层各扫一遍，
             * 每层只从 base 起——这就是不重跑全解的关键。 */
            int base = r->enum_seen_n;
            base_end = b->fact_count;
            for (L = 0; L < r->premise_count; L++) {
                EnumState d;
                memset(&d, 0, sizeof(d));
                memset(d.choice, 0xff, sizeof(d.choice));
                d.layer = L;
                d.base = base;
                while (rule_next_solution(b, r, &d, bind)) {
                    resolve_tri(r->conclusion, bind, con);
                    if (derive_one(b, r, order[oi], con, bind)) progressed = 1;
                }
            }
            /* 本轮自己推出的结论留给下一轮，免得自链规则漏算一步 */
            r->enum_seen_n = base_end;
            continue;
        }

        if (!r->enum_valid) {
            memset(&r->es, 0, sizeof(r->es));
            memset(r->es.choice, 0xff, sizeof(r->es.choice));
            r->es.layer = -1;
        }

        /* 完整枚举该规则在当前事实库上的全部绑定组合 */
        while (rule_next_solution(b, r, &r->es, bind)) {
            resolve_tri(r->conclusion, bind, con);
            if (derive_one(b, r, order[oi], con, bind)) {
                progressed = 1;
                if (engine_legacy_mode()) return 1;   /* 老行为：推一条就重来 */
                r->enum_valid = 1;
                r->enum_epoch = b->fact_epoch;
            }
        }
        /* 枚举到底：记住已饱和，并把"已检查到哪条事实"推到当前边界 */
        if (engine_legacy_mode()) continue;   /* 对照模式：不留进度，每轮从头 */
        r->enum_valid = 1;
        r->enum_finished = 1;
        r->enum_seen_n = b->fact_count;
        r->enum_epoch = b->fact_epoch;
    }
    return progressed;
}

void engine_think(Brain *b, int max_steps)
{
    int idle = 0;
    int step;
    if (!b) return;
    arena_reset(&b->arena);
    for (step = 0; step < max_steps; step++) {
        if (engine_forward_step(b)) { idle = 0; continue; }
        if (++idle >= 2) break;
        diverge(b);
    }
    arena_reset(&b->arena);   /* O(1) 回收全部热记忆 */
}

/* ==================== 自举：轨迹归纳 / 候选晋升 / 错误抽象 ==================== */
static int tri_equal(const int a[3], const int c[3])
{
    int k;
    for (k = 0; k < 3; k++) if (a[k] != c[k]) return 0;
    return 1;
}

/* 候选规则结论含变量 X/Y/Z/W，确认时按模式匹配具体结论 */
static int pattern_matches(const int pat[3], const int con[3])
{
    int k;
    for (k = 0; k < 3; k++) {
        if (AIC_IS_VAR(pat[k]) || pat[k] == AIC_WILDCARD) continue;
        if (pat[k] != con[k]) return 0;
    }
    return 1;
}

static void resolve_with_bind(const int pat[3], const int bind[2], int out[3])
{
    int k;
    for (k = 0; k < 3; k++) out[k] = bind_value(pat[k], bind);
    for (k = 0; k < 3; k++) if (out[k] <= 0) out[k] = AIC_WILDCARD;
}

static int rule_pattern_equal(const Rule *a, const Rule *b)
{
    int p, k;
    if (!a || !b) return 0;
    if (a->premise_count != b->premise_count) return 0;
    if (a->conclusion_polarity != b->conclusion_polarity) return 0;
    for (k = 0; k < 3; k++) if (a->conclusion[k] != b->conclusion[k]) return 0;
    for (p = 0; p < a->premise_count; p++)
        for (k = 0; k < 3; k++)
            if (a->premises[p][k] != b->premises[p][k]) return 0;
    return 1;
}

/* 同构判定：结构相同、谓词逐位相同、变量的等价类划分相同，
 * 只有常量不同 —— 这样的两条规则互不增加信息。
 *
 * 与 rule_pattern_equal 的区别：后者要求符号 ID 逐一相等（连常量都相同），
 * 只能挡住"一字不差"的重复；同构判定挡的是"换个常量又来一遍"。
 * 谓词位不参与通配：谓词变了就是另一条法则，比如"含指令->含数据传送指令"
 * 与"含指令->含算术指令"结论谓词相同但客体不同……所以再看客体是否同为常量。
 */
static int rule_isomorphic(const Rule *a, const Rule *b)
{
    int p, k;
    int slot_map[AIC_BIND_CAP];
    if (!a || !b) return 0;
    if (a->premise_count != b->premise_count) return 0;
    if (a->conclusion_polarity != b->conclusion_polarity) return 0;
    for (k = 0; k < AIC_BIND_CAP; k++) slot_map[k] = -2;   /* -2=未映射 */

    for (p = 0; p <= a->premise_count; p++) {
        const int *ra = (p < a->premise_count) ? a->premises[p] : a->conclusion;
        const int *rb = (p < a->premise_count) ? b->premises[p] : b->conclusion;
        if (p < a->premise_count) {
            int pa = a->premise_polarity[p] ? a->premise_polarity[p] : 1;
            int pb = b->premise_polarity[p] ? b->premise_polarity[p] : 1;
            if (pa != pb) return 0;
        }
        for (k = 0; k < 3; k++) {
            if (k == 1) {                       /* 谓词位：必须完全一致 */
                if (ra[k] != rb[k]) return 0;
                continue;
            }
            if (AIC_IS_VAR(ra[k]) != AIC_IS_VAR(rb[k])) return 0;
            if (AIC_IS_VAR(ra[k])) {
                /* 变量等价类必须同构：a 的同一个变量在 b 里也必须始终是同一个 */
                int sa = AIC_VAR_SLOT(ra[k]), sb = AIC_VAR_SLOT(rb[k]);
                if (sa < 0 || sa >= AIC_BIND_CAP || sb < 0 || sb >= AIC_BIND_CAP) return 0;
                if (slot_map[sa] == -2) slot_map[sa] = sb;
                else if (slot_map[sa] != sb) return 0;
            }
            /* 常量位一律通配：这正是"换了常量又来一遍"要被挡住的地方 */
        }
    }
    return 1;
}

/* θ-包摄：已有法则 gen 是否已经蕴含候选 spec。
 *
 * 判据（单结论 Horn 规则的标准定义）：存在一个替换 θ，使得
 *   θ(gen 的每条前提) 都能在 spec 的前提里找到同极性的一一对应，
 *   且 θ(gen 的结论) 与 spec 的结论逐位相等。
 * 满足就意味着：spec 能推出的每一条结论，gen 早就推得出，spec 不增信息。
 *
 * 方向不能搞反：gen 更一般才拦 spec；若 gen 比 spec 更特殊（gen 带常量），
 * 单方向合一必然失败，于是放过——那是真正的特化，不是冗余。
 */
static int sub_bind(int sv, int cv, int map[AIC_BIND_CAP])
{
    if (AIC_IS_VAR(sv)) {
        int sl = AIC_VAR_SLOT(sv);
        if (sl < 0 || sl >= AIC_BIND_CAP) return 0;
        if (map[sl] == 0) { map[sl] = cv; return 1; }   /* 0 = 未绑定（常量 ID 从 1 起） */
        return map[sl] == cv;
    }
    return sv == cv;    /* gen 的常量必须与 spec 完全一致 */
}

static int sub_unify_tri(const int g[3], const int c[3], int map[AIC_BIND_CAP])
{
    int k;
    for (k = 0; k < 3; k++)
        if (!sub_bind(g[k], c[k], map)) return 0;
    return 1;
}

static int rule_subsumes(const Rule *gen, const Rule *spec)
{
    int map[AIC_BIND_CAP], used[AIC_PREMISE_CAP];
    int gp, sp, k, found;
    if (!gen || !spec) return 0;
    if (gen->premise_count <= 0 || gen->premise_count > spec->premise_count) return 0;
    if (gen->conclusion_polarity != spec->conclusion_polarity) return 0;

    memset(map, 0, sizeof(map));
    memset(used, 0, sizeof(used));
    for (gp = 0; gp < gen->premise_count; gp++) {
        int gpol = gen->premise_polarity[gp] ? gen->premise_polarity[gp] : 1;
        found = 0;
        for (sp = 0; sp < spec->premise_count; sp++) {
            int save[AIC_BIND_CAP];
            int spol = spec->premise_polarity[sp] ? spec->premise_polarity[sp] : 1;
            if (used[sp] || spol != gpol) continue;
            memcpy(save, map, sizeof(save));
            if (sub_unify_tri(gen->premises[gp], spec->premises[sp], map)) {
                used[sp] = 1;
                found = 1;
                break;
            }
            memcpy(map, save, sizeof(map));   /* 回溯：这次配对不成立，换下一条 */
        }
        if (!found) return 0;
    }
    /* 结论必须被 θ 实例化后逐位相等 */
    {
        int res[3];
        for (k = 0; k < 3; k++) {
            int gv = gen->conclusion[k];
            if (AIC_IS_VAR(gv)) {
                int sl = AIC_VAR_SLOT(gv);
                if (sl < 0 || sl >= AIC_BIND_CAP || map[sl] == 0) return 0;
                res[k] = map[sl];
            } else res[k] = gv;
        }
        if (res[0] != spec->conclusion[0] || res[1] != spec->conclusion[1] ||
            res[2] != spec->conclusion[2]) return 0;
    }
    return 1;
}

/* 候选是假设，先只查溯源；门禁冲突留到晋升时再判定 */
static int add_candidate_rule(Brain *b, const Rule *src,
                              const char *case_id, const char *tag)
{
    Rule r;
    char id[32];
    int i;

    if (!b || !src || src->premise_count <= 0) return 0;
    snprintf(id, sizeof(id), "%s_%s", tag ? tag : "BOOT", case_id ? case_id : "X");
    for (i = 0; i < b->rule_count; i++) {
        if (strcmp(b->rules[i].rule_id, id) == 0) return 0;
        if (rule_pattern_equal(&b->rules[i], src)) return 0;
    }

    /* 收敛：已有法则实证满 N 次，就不再生同构候选。
     * 只拦"候选"，不拦授课——显式教进来的规则永远照收，
     * 人给的知识不该被统计量挡在门外。 */
    for (i = 0; i < b->rule_count; i++) {
        const Rule *old = &b->rules[i];
        if (old->candidate || !old->active) continue;
        if (old->support_count < engine_converge_n()) continue;
        if (!rule_isomorphic(old, src) && !rule_subsumes(old, src)) continue;
        b->converged_blocked++;
        printf("[收敛] 拒绝候选 %s：%s %s（实证 %d 次 ≥ 阈值 %d），再派生不增信息\n",
               id,
               rule_isomorphic(old, src) ? "与既有法则同构：" : "被既有法则蕴含：",
               old->rule_id, old->support_count, engine_converge_n());
        return 0;
    }
    r = *src;
    snprintf(r.rule_id, sizeof(r.rule_id), "%s", id);
    snprintf(r.source_case, sizeof(r.source_case), "%s", case_id ? case_id : "");
    snprintf(r.origin, sizeof(r.origin), "bootstrap:%s/%s",
             tag ? tag : "chain", case_id ? case_id : "none");
    r.candidate = 1;
    r.confirmations = 0;
    r.verified_count = 1;
    r.active = 1;
    if (guard_check_origin(r.origin) != 0) return 0;
    /* 候选也要过类型推导：推不出来的假设不值得占规则库一格 */
    engine_rule_typecheck(b, &r);
    if (r.type_conflict) {
        printf("[自举] 候选 %s 签名自相矛盾，已丢弃：%s\n", r.rule_id, r.type_note);
        return 0;
    }
    if (b->rule_count >= AIC_RULE_CAP) return 0;
    b->rules[b->rule_count++] = r;
    printf("[自举] 生成候选规则 %s，等待独立证据确认\n", r.rule_id);
    return 1;
}

/* 元结论1：A→B 且 B→C 在同一成功轨迹中先后出现，提炼 A→C */
static int induce_chains(Brain *b, const char *case_id)
{
    int added = 0, i, j, p, k, serial = 0;
    int from;

    if (!b || !case_id) return 0;
    /* 每条案例结束都归纳一次，而老实现每次把整条轨迹两两配一遍：
     * 轨迹攒到八千条以后，光是重复配对就把训练时间翻倍。
     * 新链必定至少含一条新轨迹，所以只需枚举 j 落在新增区间的那一半。 */
    from = engine_legacy_mode() ? 0 : b->induce_from;
    if (from > b->trace_count) from = 0;
    for (i = 0; i < b->trace_count; i++) {
        TraceStep *ti = &b->trace[i];
        Rule *r1;
        if (ti->fired_rule < 0 || ti->fired_rule >= b->rule_count) continue;
        r1 = &b->rules[ti->fired_rule];
        if (!r1->active) continue;

        for (j = (i + 1 > from ? i + 1 : from); j < b->trace_count; j++) {
            TraceStep *tj = &b->trace[j];
            Rule *r2;
            Rule nr;
            char tag[32];
            int matched = 0;

            if (tj->fired_rule < 0 || tj->fired_rule >= b->rule_count) continue;
            r2 = &b->rules[tj->fired_rule];
            if (!r2->active) continue;

            /* R2 的某个已绑定前提，正是 R1 推出的结论 */
            for (p = 0; p < r2->premise_count; p++) {
                int res[3];
                resolve_with_bind(r2->premises[p], tj->bind, res);
                if (tri_equal(res, ti->conclusion)) { matched = 1; break; }
            }
            if (!matched) continue;

            memset(&nr, 0, sizeof(nr));
            nr.premise_count = r1->premise_count;
            for (p = 0; p < r1->premise_count; p++)
                for (k = 0; k < 3; k++) nr.premises[p][k] = r1->premises[p][k];
            for (k = 0; k < 3; k++) nr.conclusion[k] = r2->conclusion[k];
            nr.conclusion_polarity = r2->conclusion_polarity;

            snprintf(tag, sizeof(tag), "BOOT_CHAIN_%d", ++serial);
            if (add_candidate_rule(b, &nr, case_id, tag)) added++;
        }
    }
    b->induce_from = b->trace_count;
    return added;
}

/* 元结论2+4：候选经两次独立案例确认、且确实能在事实库上触发，才晋升 */
static int case_mark_once(char marks[AIC_CASE_MARK_CAP][24], const char *case_id)
{
    int i;
    if (!case_id || !case_id[0]) return 0;
    for (i = 0; i < AIC_CASE_MARK_CAP; i++) {
        if (marks[i][0] == '\0') break;
        if (strcmp(marks[i], case_id) == 0) return 0;   /* 同一案例不重复计数 */
    }
    if (i >= AIC_CASE_MARK_CAP) return 0;
    snprintf(marks[i], 24, "%s", case_id);
    return 1;
}

static int confirm_and_promote(Brain *b, const TrainCase *c)
{
    int i, promoted = 0;
    if (!b || !c) return 0;
    for (i = 0; i < b->rule_count; i++) {
        Rule *r = &b->rules[i];
        if (!r->candidate || !r->active) continue;
        if (strcmp(r->source_case, c->case_id) == 0) continue;
        if (!pattern_matches(r->conclusion, c->expect) ||
            r->conclusion_polarity != c->expect_polarity) continue;

        /* 确认偏差的两个来源都要堵住：
         * 1) 同一案例重复确认 -> 按案例去重；
         * 2) 前提根本立不住的空头规则 -> 必须在事实库上真能触发。 */
        if (!case_mark_once(r->confirm_case, c->case_id)) continue;
        r->confirmations++;
        printf("[自举] 候选 %s 获得独立证据 %s（%d/2）\n",
               r->rule_id, c->case_id, r->confirmations);
        if (r->confirmations < 2) continue;

        if (!rule_has_support(b, r)) {
            r->active = 0;
            printf("[自举] %s 前提在事实库上立不住，确认无效，已丢弃\n", r->rule_id);
            continue;
        }
        /* 类型上自相矛盾的候选不许晋升：它不是"还没被证实"，而是"不可能成立" */
        engine_rule_typecheck(b, r);
        if (r->type_conflict) {
            r->active = 0;
            printf("[自举] %s 类型推导失败，不予晋升：%s\n", r->rule_id, r->type_note);
            continue;
        }
        if (guard_rule(b, r) == 1) {
            r->active = 0;
            printf("[自举] %s 晋升时被门禁拦截，已丢弃\n", r->rule_id);
            continue;
        }
        r->candidate = 0;
        r->verified_count = 50;
        printf("[自举] 候选 %s 晋升为正式规则\n", r->rule_id);
        git_store_commit_rule(b, "cold_repo", r->rule_id,
                              "自举晋升：两个独立案例确认且前提可触发");
        promoted++;
    }
    return promoted;
}

/* 元结论3：反向案例不写 FIX_RULE，也能从四字段自动生成修正候选 */
static int abstract_from_error(Brain *b, const TrainCase *c)
{
    Rule nr;
    int need, k, s;
    if (!b || !c || c->is_positive || c->fact_count < 1) return 0;
    if (c->fix_rule_id[0] || !c->correct_chain[0]) return 0;

    need = engine_sym_find(b, "需二次核验");
    if (need < 1) need = engine_sym_intern(b, "需二次核验", 2, "bootstrap:error");

    memset(&nr, 0, sizeof(nr));
    nr.premise_count = 1;
    for (k = 0; k < 3; k++) {
        int v = c->facts[0][k];
        s = 0;
        if (v == c->facts[0][0]) { nr.premises[0][k] = AIC_VAR_X; s = 1; }
        else if (v == c->facts[0][2]) { nr.premises[0][k] = AIC_VAR_Y; s = 1; }
        if (!s) nr.premises[0][k] = v;
    }
    nr.conclusion[0] = AIC_VAR_X;
    nr.conclusion[1] = need;
    nr.conclusion[2] = AIC_VAR_Y;
    nr.conclusion_polarity = 1;
    return add_candidate_rule(b, &nr, c->case_id, "BOOT_FIX");
}

/* 元结论5：反例证伪。规则不是只能被证实——反例削证据计数，
 * 削到零就停用。这是自举闭环缺的另一半：没有证伪，知识只增不减。 */
int engine_refute(Brain *b, const char *rule_id, const char *case_id, const char *why)
{
    int i;
    if (!b || !rule_id) return 0;
    for (i = 0; i < b->rule_count; i++) {
        Rule *r = &b->rules[i];
        if (strcmp(r->rule_id, rule_id) != 0) continue;
        if (!case_mark_once(r->refute_case, case_id)) return 0;
        r->refute_count++;
        r->verified_count -= AIC_REFUTE_STEP;
        if (r->verified_count <= 0) {
            r->verified_count = 0;
            r->active = 0;
        }
        printf("[证伪] %s 被反例 %s 削证：剩余证据 %d，反例 %d%s\n",
               r->rule_id, case_id ? case_id : "?", r->verified_count,
               r->refute_count, r->active ? "" : " -> 规则停用");
        engine_trace_add(b, i, r->conclusion,
                         r->active ? "反例削证(规则仍在)" : "反例削证(规则停用)");
        git_store_commit_rule(b, "cold_repo", r->rule_id,
                              why ? why : "反例证伪：证据计数下调");
        return 1;
    }
    printf("[证伪] 规则库中没有 %s，反例只进错误记忆\n", rule_id);
    return 0;
}

/* 经验沉淀：记下"哪个案例、推出什么、直接原因是什么"，供跨案例归纳 */
int engine_experience_add(Brain *b, const char *case_id, const int tri[3],
                          int polarity, const int cause[3])
{
    ExpItem *e;
    if (!b || !case_id || !tri) return 0;
    if (b->exp_count >= AIC_EXP_CAP) return 0;
    e = &b->exp[b->exp_count++];
    snprintf(e->case_id, sizeof(e->case_id), "%s", case_id);
    memcpy(e->tri, tri, sizeof(e->tri));
    e->polarity = polarity;
    if (cause) memcpy(e->cause, cause, sizeof(e->cause));
    else { e->cause[0] = AIC_WILDCARD; e->cause[1] = AIC_WILDCARD; e->cause[2] = AIC_WILDCARD; }
    return 1;
}

/* 最小一般化：两个具体事实逐位比对，相同留常量，不同换变量。
 * 谓词位必须相同——谓词不同就不是同构，不能硬套。 */
static int anti_unify(const int a[3], const int c[3], int out[3])
{
    int k, nx = 0;
    if (a[1] != c[1]) return 0;
    out[1] = a[1];
    for (k = 0; k < 3; k += 2) {
        if (a[k] > 0 && a[k] == c[k]) out[k] = a[k];
        else out[k] = AIC_VAR_X - nx++;
    }
    return 1;
}

/* 找某结论最近一次被推出的原因前提（按当时绑定实例化） */
static int recent_cause(const Brain *b, const int tri[3], int cause[3], int *pol)
{
    int i;
    for (i = b->trace_count - 1; i >= 0; i--) {
        const TraceStep *t = &b->trace[i];
        const Rule *r;
        if (t->fired_rule < 0 || t->fired_rule >= b->rule_count) continue;
        if (!tri_equal(t->conclusion, tri)) continue;
        r = &b->rules[t->fired_rule];
        if (r->premise_count <= 0) return 0;
        resolve_tri(r->premises[0], t->bind, cause);
        if (pol) *pol = t->polarity;
        return 1;
    }
    return 0;
}

/* 元结论6：跨案例最小一般化。
 * 两个不同案例推出同谓词结论、且各自的原因前提同构时，把差异处换成变量，
 * 得到一条"类比规则"。它只是候选——要第三个案例确认，也要经得起反例。 */
int engine_generalize(Brain *b, const char *case_id)
{
    int i, j, added = 0;
    if (!b || !case_id) return 0;
    for (i = 0; i < b->exp_count; i++) {
        ExpItem *ea = &b->exp[i];
        for (j = i + 1; j < b->exp_count; j++) {
            ExpItem *eb = &b->exp[j];
            Rule nr;
            int con[3], pre[3];
            char tag[32];
            /* 必须来自两个不同案例：同一案例里的巧合不能当规律 */
            if (strcmp(ea->case_id, eb->case_id) == 0) continue;
            if (ea->polarity != eb->polarity) continue;
            if (!anti_unify(ea->tri, eb->tri, con)) continue;
            if (!anti_unify(ea->cause, eb->cause, pre)) continue;

            memset(&nr, 0, sizeof(nr));
            nr.premise_count = 1;
            memcpy(nr.premises[0], pre, sizeof(pre));
            nr.premise_polarity[0] = 1;
            memcpy(nr.conclusion, con, sizeof(con));
            nr.conclusion_polarity = ea->polarity;
            snprintf(tag, sizeof(tag), "BOOT_GEN_%d_%d", i, j);
            printf("[归纳] 由 %s 与 %s 最小一般化出模式\n", ea->case_id, eb->case_id);
            if (add_candidate_rule(b, &nr, case_id, tag)) added++;
        }
    }
    return added;
}

int engine_active_rule_count(const Brain *b)
{
    int i, n = 0;
    if (!b) return 0;
    for (i = 0; i < b->rule_count; i++) if (b->rules[i].active) n++;
    return n;
}

int engine_bootstrap(Brain *b, const TrainCase *c, int inference_ok)
{
    int n = 0;
    if (!b || !c) return -1;
    if (c->is_positive && inference_ok) {
        n += induce_chains(b, c->case_id);
        n += confirm_and_promote(b, c);
        if (c->generalize) {
            int cause[3], pol = 1;
            if (engine_fact_exists(b, c->expect, c->expect_polarity) &&
                recent_cause(b, c->expect, cause, &pol)) {
                engine_experience_add(b, c->case_id, c->expect, pol, cause);
                n += engine_generalize(b, c->case_id);
            }
        }
    } else if (!c->is_positive) {
        n += abstract_from_error(b, c);
    }
    return n;
}

/* ==================== 种子规则 ==================== */
static void add_rule(Brain *b, Rule *r)
{
    int conflict;
    engine_rule_typecheck(b, r);
    if (r->type_conflict)
        printf("[类型] %s 签名自相矛盾，永不触发：%s\n", r->rule_id, r->type_note);
    conflict = guard_rule(b, r);
    if (conflict == 1) {
        char note[96];
        r->active = 0;
        snprintf(note, sizeof(note), "冲突消解:保护元规则,禁用%s", r->rule_id);
        engine_trace_add(b, -1, r->conclusion, note);
        printf("[门禁] %s 与已验证元规则冲突，已禁用\n", r->rule_id);
    }
    if (b->rule_count < AIC_RULE_CAP) b->rules[b->rule_count++] = *r;
}

void engine_load_seed_rules(Brain *b)
{
    int h, e, need, same;
    Rule m1, v1, bad;

    /* 先立签名，再立规则：规则的类型约束是从签名推出来的 */
    engine_type_seed_sigs(b);
    engine_sym_intern(b, "文件A", 1, "seed:demo");
    engine_sym_intern(b, "文件B", 1, "seed:demo");
    h     = engine_sym_intern(b, "哈希一致", 2, "seed:predicate");
    e     = engine_sym_intern(b, "实体一致", 2, "seed:predicate");
    need  = engine_sym_intern(b, "需二次核验", 2, "seed:predicate");
    same  = engine_sym_intern(b, "同源", 2, "seed:predicate");
    engine_sym_intern(b, "待验证", 2, "seed:diverge");

    /* M1：单一证据 -> 需二次核验（已验证元规则） */
    memset(&m1, 0, sizeof(m1));
    strcpy(m1.rule_id, "M1_SINGLE_EVIDENCE");
    m1.premises[0][0] = AIC_VAR_X; m1.premises[0][1] = h; m1.premises[0][2] = AIC_VAR_Y;
    m1.premise_count = 1;
    m1.conclusion[0] = AIC_VAR_X; m1.conclusion[1] = need; m1.conclusion[2] = AIC_VAR_Y;
    m1.conclusion_polarity = 1;
    strcpy(m1.origin, "seed:meta/single-evidence");
    m1.verified_count = 100;
    m1.active = 1;
    add_rule(b, &m1);

    /* V1：实体一致 -> 同源（二次核验规则） */
    memset(&v1, 0, sizeof(v1));
    strcpy(v1.rule_id, "V1_ENTITY_CHECK");
    v1.premises[0][0] = AIC_VAR_X; v1.premises[0][1] = e; v1.premises[0][2] = AIC_VAR_Y;
    v1.premise_count = 1;
    v1.conclusion[0] = AIC_VAR_X; v1.conclusion[1] = same; v1.conclusion[2] = AIC_VAR_Y;
    v1.conclusion_polarity = 1;
    strcpy(v1.origin, "seed:verified/entity-check");
    v1.verified_count = 10;
    v1.active = 1;
    add_rule(b, &v1);

    /* BAD：未验证的天真规则，尝试直接终判 -> 门禁冲突消解 */
    memset(&bad, 0, sizeof(bad));
    strcpy(bad.rule_id, "R_BAD_DIRECT_SAME");
    bad.premises[0][0] = AIC_VAR_X; bad.premises[0][1] = h; bad.premises[0][2] = AIC_VAR_Y;
    bad.premise_count = 1;
    bad.conclusion[0] = AIC_VAR_X; bad.conclusion[1] = same; bad.conclusion[2] = AIC_VAR_Y;
    bad.conclusion_polarity = 1;
    strcpy(bad.origin, "unverified:direct-same");
    bad.verified_count = 0;
    bad.active = 1;
    add_rule(b, &bad);
}
