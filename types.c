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

/* types.c —— 论元类型签名（第三步）
 *
 * 符号主义系统里，"X 能与 Y 同源"这种断言的真假，首先取决于 X 能不能
 * 站在这个位置上。猫不能站在"文件"的论元位置上，不是因为它碰巧没被观察
 * 到——它在类型上就不成立。这一层就是给谓词加论元类型签名：
 *
 *   谓词 "哈希一致" : 文件 × 文件 -> 命题
 *
 * 三条纪律：
 *   1) 类型未知不设防。TYPE_ANY 与任何类型相容——没有类型信息不等于类型不符，
 *      与"没有记录不等于已知为假"是同一条开放世界纪律。
 *   2) 类型只做二值判定，不打分、不排序、不参与"更像"的软比较。
 *   3) 显式声明优先于词法猜测：DECL= 可以推翻根据名字猜出来的类型。
 *
 * 类型格（格序：上宽下窄）
 *     任意
 *      └ 实体 ─┬ 文件 ─ 源码
 *              ├ 进程 ─ 服务
 *              ├ 模块 / 设备 / 主机 / 寄存器 / 指令 / 数值 / 动物
 * "源码是文件"、"服务是进程"是子类型关系：要求文件的签名接受源码。
 */
#include "aic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ==================== 类型名表 ==================== */
static const struct { const char *name; int type; } g_type_names[] = {
    { "any",         TYPE_ANY },
    { "*",           TYPE_ANY },
    { "任意",        TYPE_ANY },
    { "entity",      TYPE_ENTITY },
    { "实体",        TYPE_ENTITY },
    { "file",        TYPE_FILE },
    { "文件",        TYPE_FILE },
    { "source",      TYPE_SOURCE },
    { "源码",        TYPE_SOURCE },
    { "源文件",      TYPE_SOURCE },
    { "process",     TYPE_PROCESS },
    { "进程",        TYPE_PROCESS },
    { "程序",        TYPE_PROCESS },
    { "service",     TYPE_SERVICE },
    { "服务",        TYPE_SERVICE },
    { "module",      TYPE_MODULE },
    { "模块",        TYPE_MODULE },
    { "device",      TYPE_DEVICE },
    { "设备",        TYPE_DEVICE },
    { "host",        TYPE_HOST },
    { "主机",        TYPE_HOST },
    { "register",    TYPE_REGISTER },
    { "寄存器",      TYPE_REGISTER },
    { "instruction", TYPE_INSTRUCTION },
    { "指令",        TYPE_INSTRUCTION },
    { "number",      TYPE_NUMBER },
    { "数值",        TYPE_NUMBER },
    { "animal",      TYPE_ANIMAL },
    { "动物",        TYPE_ANIMAL },
    /* 内核域 */
    { "op",          TYPE_OP },
    { "操作",        TYPE_OP },
    { "call",        TYPE_OP },
    { "pointer",     TYPE_POINTER },
    { "ptr",         TYPE_POINTER },
    { "指针",        TYPE_POINTER },
    { "lock",        TYPE_LOCK },
    { "锁",          TYPE_LOCK },
    { "errcode",     TYPE_ERRCODE },
    { "errno",       TYPE_ERRCODE },
    { "错误码",      TYPE_ERRCODE },
    { "func",        TYPE_FUNC },
    { "function",    TYPE_FUNC },
    { "函数",        TYPE_FUNC },
    { NULL, 0 }
};

const char *engine_type_name(int t)
{
    switch (t) {
    case TYPE_FILE:        return "文件";
    case TYPE_SOURCE:      return "源码";
    case TYPE_PROCESS:     return "进程";
    case TYPE_SERVICE:     return "服务";
    case TYPE_MODULE:      return "模块";
    case TYPE_DEVICE:      return "设备";
    case TYPE_HOST:        return "主机";
    case TYPE_REGISTER:    return "寄存器";
    case TYPE_INSTRUCTION: return "指令";
    case TYPE_NUMBER:      return "数值";
    case TYPE_ANIMAL:      return "动物";
    case TYPE_OP:          return "操作";
    case TYPE_POINTER:     return "指针";
    case TYPE_LOCK:        return "锁";
    case TYPE_ERRCODE:     return "错误码";
    case TYPE_FUNC:        return "函数";
    case TYPE_ENTITY:      return "实体";
    case TYPE_ANY:         return "任意";
    default:               return "未知";
    }
}

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

int engine_type_parse(const char *s)
{
    int i;
    if (!s) return -1;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    for (i = 0; g_type_names[i].name; i++)
        if (ci_equal(s, g_type_names[i].name)) return g_type_names[i].type;
    return -1;
}

/* ==================== 词法猜测：名字里带什么就是什么 ==================== */
/* 扩展名按"结尾"判定，"demo.cpython-313.pyc" 不能被 .c 抢走 */
static const struct { const char *suf; int type; } g_exts[] = {
    { ".pyc",   TYPE_FILE },
    { ".class", TYPE_FILE },
    { ".o",     TYPE_FILE },
    { ".so",    TYPE_FILE },
    { ".c",     TYPE_SOURCE },
    { ".h",     TYPE_SOURCE },
    { ".cpp",   TYPE_SOURCE },
    { ".cc",    TYPE_SOURCE },
    { ".py",    TYPE_SOURCE },
    { ".js",    TYPE_SOURCE },
    { ".java",  TYPE_SOURCE },
    { ".s",     TYPE_SOURCE },
    { ".asm",   TYPE_SOURCE },
    { ".rs",    TYPE_SOURCE },
    { ".go",    TYPE_SOURCE },
    { NULL, 0 }
};

/* 关键词按顺序命中：先写的赢，所以"更专"的词必须排在"更泛"的词前面 */
static const struct { const char *kw; int type; } g_lexicon[] = {
    { "源文件", TYPE_SOURCE },   /* 必须排在"文件"前面：更专的词先命中 */
    { "源码",   TYPE_SOURCE },
    { "文件",   TYPE_FILE },
    { "二进制", TYPE_FILE },
    { "镜像",   TYPE_FILE },
    { "归档",   TYPE_FILE },
    { "日志",   TYPE_FILE },
    { "分片",   TYPE_FILE },
    { "可执行", TYPE_FILE },
    { "字节码", TYPE_FILE },
    { "库",     TYPE_FILE },
    { "程序",   TYPE_PROCESS },
    { "进程",   TYPE_PROCESS },
    { "线程",   TYPE_PROCESS },
    { "服务",   TYPE_SERVICE },
    { "模块",   TYPE_MODULE },
    { "组件",   TYPE_MODULE },
    { "宿主机", TYPE_HOST },
    { "主机",   TYPE_HOST },
    { "内核域", TYPE_HOST },
    { "寄存器", TYPE_REGISTER },
    { "插槽",   TYPE_DEVICE },
    { "磁盘",   TYPE_DEVICE },
    { "盘",     TYPE_DEVICE },
    { "内存",   TYPE_DEVICE },
    { "芯片",   TYPE_DEVICE },
    { "处理器", TYPE_DEVICE },
    { "至强",   TYPE_DEVICE },
    { "锐龙",   TYPE_DEVICE },
    { "霄龙",   TYPE_DEVICE },
    { "CPU",    TYPE_DEVICE },
    { "显卡",   TYPE_DEVICE },
    { "指令",   TYPE_INSTRUCTION },
    { "AVX",    TYPE_INSTRUCTION },
    { "SSE",    TYPE_INSTRUCTION },
    { "猫",     TYPE_ANIMAL },
    { "狗",     TYPE_ANIMAL },
    { "动物",   TYPE_ANIMAL },
    { NULL, 0 }
};

static int all_digits(const char *s)
{
    if (!*s) return 0;
    while (*s) {
        if (!isdigit((unsigned char)*s)) return 0;
        s++;
    }
    return 1;
}

static int ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    if (b > a) return 0;
    return strcmp(s + a - b, suf) == 0;
}

/* 内核函数名：整名精确匹配才算"函数"。注意不能按前缀判——
 * kmalloc@quota_tree.c:117 是调用点（操作），不是函数本身。 */
static const char *g_kfuncs[] = {
    "kmalloc", "kzalloc", "kcalloc", "krealloc", "kvmalloc", "vmalloc", "vzalloc",
    "kmemdup", "kmemdup_nul", "kstrdup", "kstrndup", "kmem_cache_alloc",
    "devm_kzalloc", "devm_kcalloc", "alloc_skb", "__get_free_pages",
    "mutex_lock", "mutex_unlock", "spin_lock", "spin_unlock", "read_lock", "write_lock",
    "down_read", "down_write", "up_read", "up_write",
    "kfree", "kvfree", "vfree", "IS_ERR", "PTR_ERR", "ERR_PTR",
    NULL
};

/* 锁的命名形态：C 里锁就是句柄，带 _lock / ->lock 的标识符按锁处理。
 * 这是形态判定，不是语义理解——所以只当"未声明时的兜底"。 */
static int looks_like_lock(const char *s)
{
    size_t a = strlen(s);
    if (a >= 5 && strcmp(s + a - 5, "_lock") == 0) return 1;
    if (a >= 6 && strcmp(s + a - 6, "->lock") == 0) return 1;
    return 0;
}

int engine_type_infer(const char *text)
{
    int i;
    if (!text || !text[0]) return TYPE_ANY;
    if (all_digits(text)) return TYPE_NUMBER;
    for (i = 0; g_exts[i].suf; i++)
        if (ends_with(text, g_exts[i].suf)) return g_exts[i].type;
    for (i = 0; g_kfuncs[i]; i++)
        if (strcmp(text, g_kfuncs[i]) == 0) return TYPE_FUNC;
    if (looks_like_lock(text)) return TYPE_LOCK;
    for (i = 0; g_lexicon[i].kw; i++)
        if (strstr(text, g_lexicon[i].kw)) return g_lexicon[i].type;
    return TYPE_ANY;
}

/* ==================== 符号类型 ==================== */
int engine_sym_type(const Brain *b, int id)
{
    if (!b || id <= 0 || id > b->symbol_count) return TYPE_ANY;
    return b->symbols[id - 1].dtype;
}

int engine_sym_set_type(Brain *b, int id, int t)
{
    if (!b || id <= 0 || id > b->symbol_count) return -1;
    b->symbols[id - 1].dtype = t;
    return 0;
}

/* 显式声明：不认识的名字就地创建为实体，再钉上类型 */
int engine_type_declare(Brain *b, const char *name, int t, const char *origin)
{
    int id;
    if (!b || !name || !name[0]) return -1;
    id = engine_sym_intern(b, name, 1, origin ? origin : "human:decl");
    if (id <= 0) return -1;
    if (b->symbols[id - 1].dtype != t) {
        printf("[类型] 声明 %s : %s（原判 %s）\n", name, engine_type_name(t),
               engine_type_name(b->symbols[id - 1].dtype));
        b->symbols[id - 1].dtype = t;
    }
    return id;
}

/* ==================== 谓词签名 ==================== */
int engine_pred_sig(const Brain *b, int pred, int *a1, int *a2)
{
    if (a1) *a1 = TYPE_ANY;
    if (a2) *a2 = TYPE_ANY;
    if (!b || pred <= 0 || pred > b->symbol_count) return -1;
    if (a1) *a1 = b->symbols[pred - 1].arg1_type;
    if (a2) *a2 = b->symbols[pred - 1].arg2_type;
    return 0;
}

int engine_pred_set_sig(Brain *b, int pred, int a1, int a2)
{
    if (!b || pred <= 0 || pred > b->symbol_count) return -1;
    b->symbols[pred - 1].arg1_type = a1;
    b->symbols[pred - 1].arg2_type = a2;
    /* 签名一改，所有事实的类型判定缓存立刻作废——
     * 否则旧事实还带着"按旧签名判过"的结论，检查形同虚设。 */
    b->fact_type_stale = 1;
    return 0;
}

/* 内置公理性谓词的签名：只给"论元角色确凿"的谓词签名。
 * 故意留空的（依赖 / 同源 / 基于微架构 / 含 …）是因为它们在语料里跨域重载，
 * 硬签名会把合法事实误杀——签名不是越多越好，错一条就废一条知识。 */
static const struct { const char *pred; int a1, a2; } g_seed_sigs[] = {
    { "链接为",     TYPE_ANY,     TYPE_FILE },
    { "编译为",     TYPE_ANY,     TYPE_FILE },
    { "链接成",     TYPE_FILE,    TYPE_FILE },
    { "装载进",     TYPE_FILE,    TYPE_HOST },
    { "位于",       TYPE_FILE,    TYPE_HOST },
    { "最终落在",   TYPE_PROCESS, TYPE_HOST },
    { "可达",       TYPE_PROCESS, TYPE_FILE },
    { "驻留",       TYPE_ANY,     TYPE_HOST },
    { "接在",       TYPE_DEVICE,  TYPE_DEVICE },
    { "共享带宽",   TYPE_DEVICE,  TYPE_DEVICE },
    { "通过审计",   TYPE_MODULE,  TYPE_MODULE },
    { "安全",       TYPE_MODULE,  TYPE_MODULE },
    { "按SSO认证",  TYPE_MODULE,  TYPE_SERVICE },
    { "需人工审批", TYPE_SERVICE, TYPE_MODULE },
    { "哈希一致",   TYPE_FILE,    TYPE_FILE },
    { "实体一致",   TYPE_FILE,    TYPE_FILE },
    { "支持",       TYPE_ANY,     TYPE_INSTRUCTION },
    { "可运行",     TYPE_DEVICE,  TYPE_PROCESS },
    /* 内核域公理谓词：主语位是"操作"还是"指针"必须分清——
     * 把函数名（kmalloc）当调用点用、把指针当操作使，都是真实会犯的错。 */
    { "分配出",     TYPE_OP,      TYPE_POINTER },
    { "执行",       TYPE_OP,      TYPE_ANY },
    { "满足",       TYPE_POINTER, TYPE_ANY },
    { "被",         TYPE_POINTER, TYPE_ANY },
    { "加锁于",     TYPE_OP,      TYPE_LOCK },
    { "解锁于",     TYPE_OP,      TYPE_LOCK },
    { "释放",       TYPE_OP,      TYPE_POINTER },
    { "可",         TYPE_POINTER, TYPE_ANY },
    { NULL, 0, 0 }
};

int engine_type_seed_sigs(Brain *b)
{
    int i, n = 0, pred;
    if (!b) return 0;
    for (i = 0; g_seed_sigs[i].pred; i++) {
        pred = engine_sym_intern(b, g_seed_sigs[i].pred, 2, "seed:signature");
        if (pred <= 0) continue;
        engine_pred_set_sig(b, pred, g_seed_sigs[i].a1, g_seed_sigs[i].a2);
        n++;
    }
    return n;
}

/* ==================== 相容性与格合并 ==================== */
int engine_type_compatible(int declared, int actual)
{
    if (declared == TYPE_ANY || actual == TYPE_ANY) return 1;  /* 未知不判 */
    if (declared == actual) return 1;
    if (declared == TYPE_ENTITY) return 1;                    /* 一切都至少是实体 */
    if (declared == TYPE_FILE && actual == TYPE_SOURCE) return 1;
    if (declared == TYPE_PROCESS && actual == TYPE_SERVICE) return 1;
    /* 内核域的两条真实子类型关系：
     *   锁是句柄/地址，所以"要求指针"接受锁；
     *   错误码是负的 errno，所以"要求数值"接受错误码。 */
    if (declared == TYPE_POINTER && actual == TYPE_LOCK) return 1;
    if (declared == TYPE_NUMBER && actual == TYPE_ERRCODE) return 1;
    return 0;
}

int engine_type_meet(int a, int c, int *out)
{
    if (!out) return -1;
    if (a == TYPE_ANY) { *out = c; return 0; }
    if (c == TYPE_ANY) { *out = a; return 0; }
    if (a == c) { *out = a; return 0; }
    if (engine_type_compatible(a, c)) { *out = c; return 0; }   /* c 更窄 */
    if (engine_type_compatible(c, a)) { *out = a; return 0; }
    return -1;
}

/* 事实是否违反谓词签名。why 非空时写入中文原因。 */
int engine_type_violation(const Brain *b, const int tri[3], char *why, size_t cap)
{
    int a1, a2, t1, t2;
    if (why && cap) why[0] = '\0';
    if (!b || !tri) return 0;
    if (tri[1] <= 0 || tri[1] > b->symbol_count) return 0;   /* 谓词位是变量：不判 */
    engine_pred_sig(b, tri[1], &a1, &a2);
    if (a1 == TYPE_ANY && a2 == TYPE_ANY) return 0;

    t1 = engine_sym_type(b, tri[0]);
    t2 = engine_sym_type(b, tri[2]);
    if (!engine_type_compatible(a1, t1)) {
        if (why) snprintf(why, cap, "谓词「%s」的主语要求%s，而「%s」是%s",
                          engine_sym_text(b, tri[1]), engine_type_name(a1),
                          engine_sym_text(b, tri[0]), engine_type_name(t1));
        return 1;
    }
    if (!engine_type_compatible(a2, t2)) {
        if (why) snprintf(why, cap, "谓词「%s」的宾语要求%s，而「%s」是%s",
                          engine_sym_text(b, tri[1]), engine_type_name(a2),
                          engine_sym_text(b, tri[2]), engine_type_name(t2));
        return 1;
    }
    return 0;
}

/* ==================== 规则的类型推导 ====================
 * 变量类型不是手写的，是从签名推出来的：
 *   前提 / 结论里每个论元位置上的变量，合并该位置要求的类型（格上取窄）。
 * 合并出矛盾（既要求文件又要求进程）说明这条规则永远不可能触发——
 * 这是静态可判的死规则，不必等推理跑空。
 * 注意：本函数只在已有 var_type 上继续收紧，不重置，便于重复调用与冷记忆回载。
 */
void engine_rule_typecheck(const Brain *b, Rule *r)
{
    int p, k, slot, want, rc, a1, a2, prev;
    if (!b || !r) return;
    r->type_conflict = 0;
    r->type_note[0] = '\0';
    if (r->premise_count <= 0) return;

    for (p = 0; p < r->premise_count; p++) {
        if (r->premises[p][1] <= 0) continue;
        engine_pred_sig(b, r->premises[p][1], &a1, &a2);
        for (k = 0; k < 3; k += 2) {
            int v = r->premises[p][k];
            if (!AIC_IS_VAR(v)) continue;
            slot = AIC_VAR_SLOT(v);
            if (slot < 0 || slot >= AIC_BIND_CAP) continue;
            want = (k == 0) ? a1 : a2;
            if (want == TYPE_ANY) continue;
            prev = r->var_type[slot];
            if (engine_type_meet(prev, want, &rc) != 0) {
                snprintf(r->type_note, sizeof(r->type_note),
                         "变量%c 前提%d 要求%s，此前已被要求%s：无实体能同时满足",
                         'X' + slot, p + 1, engine_type_name(want),
                         engine_type_name(prev));
                r->type_conflict = 1;
                return;
            }
            r->var_type[slot] = rc;
        }
    }

    if (r->conclusion[1] <= 0) return;
    engine_pred_sig(b, r->conclusion[1], &a1, &a2);
    for (k = 0; k < 3; k += 2) {
        int v = r->conclusion[k];
        if (!AIC_IS_VAR(v)) continue;
        slot = AIC_VAR_SLOT(v);
        if (slot < 0 || slot >= AIC_BIND_CAP) continue;
        want = (k == 0) ? a1 : a2;
        if (want == TYPE_ANY) continue;
        prev = r->var_type[slot];
        if (engine_type_meet(prev, want, &rc) != 0) {
            snprintf(r->type_note, sizeof(r->type_note),
                     "变量%c 的结论位要求%s，而前提已限定为%s：结论无法落地",
                     'X' + slot, engine_type_name(want), engine_type_name(prev));
            r->type_conflict = 1;
            return;
        }
        r->var_type[slot] = rc;
    }
}

int engine_retype_all(Brain *b)
{
    int i, shown = 0, conflict = 0;
    if (!b) return 0;
    b->type_conflicts = 0;
    for (i = 0; i < b->rule_count; i++) {
        engine_rule_typecheck(b, &b->rules[i]);
        if (!b->rules[i].type_conflict) continue;
        b->type_conflicts++;
        conflict++;
        if (shown < 6 && b->rules[i].active) {
            printf("[类型] %s 签名自相矛盾，永不触发：%s\n",
                   b->rules[i].rule_id, b->rules[i].type_note);
            shown++;
        }
    }
    return conflict;
}

/* 一句话统计，供 report 使用 */
int engine_type_stats(const Brain *b, char *out, size_t cap)
{
    int i, typed = 0;
    if (!b || !out) return -1;
    for (i = 0; i < b->symbol_count; i++)
        if (b->symbols[i].dtype != TYPE_ANY) typed++;
    snprintf(out, cap,
             "%d 个符号中 %d 个带类型，%d 条事实因论元类型不符被拒，%d 条规则签名自相矛盾",
             b->symbol_count, typed, b->type_rejects, b->type_conflicts);
    return 0;
}
