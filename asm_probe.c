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

/*
 * 模块7：指令级寄存器状态推演（x86-64 AT&T）
 *
 * 分工必须说清楚，否则就是在骗人：
 *   本文件是「传感器」，只做机械记账——rsp 增减多少、哪个寄存器被写过、
 *   某条 call 时栈顶对齐没有。这些是算术，不是判断。
 *   判断全部交给引擎：ABI 公理写成规则（asm_abi_training.txt），
 *   由前提链一步步推出「破坏调用者保存寄存器 → 违反 System V 约定 →
 *   存在致命缺陷」。删掉规则，本文件一条结论也说不出——这才是证据。
 *
 * 记账口径（相对"进函数那一刻的 rsp"，记作 0）：
 *   pushq %r        off -= 8
 *   popq  %r        off += 8
 *   subq  $N,%rsp   off -= N
 *   addq  $N,%rsp   off += N
 *   leave           off = (movq %rsp,%rbp 时的 off) + 8
 *   函数返回时 off != 0 就是栈没复原。
 *
 * 调用点对齐：System V 规定 call 指令执行前 rsp 必须 16 字节对齐。
 * 入口时 off=0（此时 rsp%16==8，因为返回地址已被压栈），
 * 因此「对齐」等价于 (off - 8) % 16 == 0。
 */

#define AP_NREG        5
#define AP_MAX_FN      64
#define AP_LINE_CAP    512
#define AP_SYM_CAP     48

static const char *AP_CS_REG[AP_NREG] = { "rbx", "r12", "r13", "r14", "r15" };

typedef struct {
    char name[AP_SYM_CAP];
    int  start_line;
    int  rsp;              /* 当前栈偏移（相对入口） */
    int  rsp_at_ret;       /* 首个 ret 时的偏移 */
    int  have_ret;
    int  rbp_off;          /* movq %rsp,%rbp 时的偏移 */
    int  have_frame;
    int  calls;
    int  bad_call;         /* call 时未对齐的次数 */
    int  bad_call_line;
    int  instr;
    int  saved[AP_NREG];   /* 在被写之前 push 过 */
    int  restored[AP_NREG];/* 返回前 pop 过 */
    int  written[AP_NREG];
    int  written_line[AP_NREG];
} ApFn;

/* 去掉 '#' 注释与首尾空白（原地） */
static void ap_trim(char *s)
{
    char *p = s, *h;
    size_t n;
    h = strchr(p, '#');
    if (h) *h = '\0';
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

/* 取助记符：第一个空白前的部分，去掉行首制表符 */
static void ap_mnemonic(const char *line, char *out, size_t cap)
{
    size_t i = 0;
    while (*line && isspace((unsigned char)*line)) line++;
    while (line[i] && !isspace((unsigned char)line[i]) && i + 1 < cap) {
        out[i] = line[i];
        i++;
    }
    out[i] = '\0';
}

/* 操作数切分：逗号分隔，但括号内的逗号（0(,%rax,4)）不算 */
static int ap_split_ops(const char *s, char ops[][64], int max)
{
    int n = 0, depth = 0;
    size_t k = 0;
    const char *p = s;
    ops[n][0] = '\0';
    for (; *p; p++) {
        if (*p == '(') depth++;
        else if (*p == ')') depth--;
        if (*p == ',' && depth == 0) {
            ops[n][k] = '\0';
            n++;
            k = 0;
            if (n >= max) return n;
            ops[n][0] = '\0';
            while (*(p + 1) == ' ') p++;
            continue;
        }
        if (k + 1 < 64) ops[n][k++] = *p;
    }
    ops[n][k] = '\0';
    return (*s) ? n + 1 : 0;
}

/* 操作数是否恰好是某个寄存器（不是 -8(%rbx) 这种内存引用） */
static int ap_is_reg(const char *op, const char *reg)
{
    return op[0] == '%' && strcmp(op + 1, reg) == 0;
}

static int ap_reg_index(const char *op)
{
    int i;
    for (i = 0; i < AP_NREG; i++)
        if (ap_is_reg(op, AP_CS_REG[i])) return i;
    return -1;
}

static void ap_fn_reset(ApFn *f, const char *name, int line)
{
    int i;
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", name);
    f->start_line = line;
    f->bad_call_line = -1;
    for (i = 0; i < AP_NREG; i++) f->written_line[i] = -1;
}

/* 处理一条指令；返回 0 正常 */
static void ap_step(ApFn *f, const char *line, int lineno)
{
    char mn[24];
    char ops[4][64];
    int nops, ri;

    ap_mnemonic(line, mn, sizeof(mn));
    if (!mn[0]) return;
    {
        const char *rest = line;
        while (*rest && isspace((unsigned char)*rest)) rest++;
        rest += strlen(mn);
        while (*rest && isspace((unsigned char)*rest)) rest++;
        nops = ap_split_ops(rest, ops, 4);
    }
    f->instr++;

    if (strcmp(mn, "pushq") == 0 || strcmp(mn, "push") == 0) {
        f->rsp -= 8;
        if (nops >= 1) {
            ri = ap_reg_index(ops[0]);
            if (ri >= 0 && f->written[ri] == 0) f->saved[ri] = 1;
        }
        return;
    }
    if (strcmp(mn, "popq") == 0 || strcmp(mn, "pop") == 0) {
        f->rsp += 8;
        if (nops >= 1) {
            ri = ap_reg_index(ops[0]);
            if (ri >= 0) f->restored[ri] = 1;
        }
        return;
    }
    if (strcmp(mn, "leave") == 0) {
        f->rsp = (f->have_frame ? f->rbp_off : f->rsp) + 8;
        return;
    }
    if (strcmp(mn, "ret") == 0 || strcmp(mn, "retq") == 0) {
        if (!f->have_ret) { f->have_ret = 1; f->rsp_at_ret = f->rsp; }
        return;
    }
    if (strcmp(mn, "call") == 0 || strcmp(mn, "callq") == 0) {
        f->calls++;
        if (((f->rsp - 8) % 16 + 16) % 16 != 0) {
            f->bad_call++;
            if (f->bad_call_line < 0) f->bad_call_line = lineno;
        }
        return;
    }

    /* 栈指针增减：subq $N,%rsp / addq $N,%rsp */
    if ((strcmp(mn, "subq") == 0 || strcmp(mn, "sub") == 0 ||
         strcmp(mn, "addq") == 0 || strcmp(mn, "add") == 0) && nops == 2) {
        if (ops[0][0] == '$' && ap_is_reg(ops[1], "rsp")) {
            int v = atoi(ops[0] + 1);
            if (mn[0] == 's') f->rsp -= v; else f->rsp += v;
            return;
        }
    }

    /* 建立/恢复帧指针：movq %rsp,%rbp / movq %rbp,%rsp */
    if (strncmp(mn, "mov", 3) == 0 && nops == 2) {
        if (ap_is_reg(ops[0], "rsp") && ap_is_reg(ops[1], "rbp")) {
            f->rbp_off = f->rsp;
            f->have_frame = 1;
            return;
        }
        if (ap_is_reg(ops[0], "rbp") && ap_is_reg(ops[1], "rsp")) {
            f->rsp = f->have_frame ? f->rbp_off + 8 : f->rsp;
            return;
        }
    }

    /* 写被调用者保存寄存器：AT&T 目的操作数在最后一位，
     * 且必须"恰好是寄存器"——写到 -8(%rbp) 是存内存，不算覆写。 */
    if (nops >= 1) {
        ri = ap_reg_index(ops[nops - 1]);
        if (ri >= 0 && !(strncmp(mn, "cmp", 3) == 0 || strncmp(mn, "test", 4) == 0)) {
            if (!f->written[ri]) {
                f->written[ri] = 1;
                f->written_line[ri] = lineno;
            }
        }
    }
}

/* ---------------- 事实发射 ---------------- */

static int ap_assert(Brain *b, const char *s, const char *p, const char *o,
                     int pol, const char *origin)
{
    int tri[3];
    tri[0] = engine_sym_intern(b, s, 1, origin);
    tri[1] = engine_sym_intern(b, p, 2, origin);
    tri[2] = engine_sym_intern(b, o, 1, origin);
    if (tri[0] <= 0 || tri[1] <= 0 || tri[2] <= 0) return -1;
    return engine_fact_assert(b, tri, pol, -1, origin);
}

/* 声明 ABI 公理用的谓词签名（幂等） */
static void ap_declare_abi(Brain *b)
{
    static const struct { const char *pred, *a1, *a2; } SIGS[] = {
        { "覆写",   "操作", "寄存器" },
        { "入栈",   "操作", "寄存器" },
        { "出栈",   "操作", "寄存器" },
        { "栈平衡", "操作", "*" },
        { "栈差",   "操作", "数值" },
        { "失齐于", "操作", "*" },
        { "破坏",   "操作", "*" },
        { "违反",   "操作", "*" },
        { "存在",   "操作", "*" }
    };
    unsigned i;
    for (i = 0; i < sizeof(SIGS) / sizeof(SIGS[0]); i++) {
        int s1 = engine_type_parse(SIGS[i].a1);
        int s2 = engine_type_parse(SIGS[i].a2);
        int pred = engine_sym_intern(b, SIGS[i].pred, 2, "asm:abi");
        engine_pred_set_sig(b, pred, s1 < 0 ? TYPE_ANY : s1, s2 < 0 ? TYPE_ANY : s2);
    }
    engine_type_declare(b, "rbx", TYPE_REGISTER, "asm:abi");
    engine_type_declare(b, "r12", TYPE_REGISTER, "asm:abi");
    engine_type_declare(b, "r13", TYPE_REGISTER, "asm:abi");
    engine_type_declare(b, "r14", TYPE_REGISTER, "asm:abi");
    engine_type_declare(b, "r15", TYPE_REGISTER, "asm:abi");
}

/* ---------------- 事实发射 ---------------- */

static void ap_tri_text(const Brain *b, const int tri[3], char *out, size_t cap)
{
    const char *s = (tri[0] > 0) ? b->symbols[tri[0] - 1].text : "*";
    const char *p = (tri[1] > 0) ? b->symbols[tri[1] - 1].text : "*";
    const char *o = (tri[2] > 0) ? b->symbols[tri[2] - 1].text : "*";
    snprintf(out, cap, "%s|%s|%s", s, p, o);
}

/* 把一个函数的机械状态翻译成低层事实。
 * 注意这里只有"观察"，没有任何"结论"：
 * 覆写/入栈/出栈/栈平衡/栈差/失齐，全是可复核的寄存器事实。 */
static int ap_emit(Brain *b, const ApFn *f, const char *origin)
{
    char num[16];
    int i, n = 0;

    engine_type_declare(b, f->name, TYPE_OP, origin);

    for (i = 0; i < AP_NREG; i++) {
        const char *r = AP_CS_REG[i];
        if (!f->written[i]) continue;
        ap_assert(b, f->name, "覆写", r, +1, origin); n++;
        /* 已知未保存 -> 显式判假，这是"已知不成立"，不是"不知道"。
         * 否定前提靠它匹配；缺了它，规则只会沉默，不会出错。 */
        ap_assert(b, f->name, "入栈", r, f->saved[i] ? +1 : -1, origin); n++;
        if (f->saved[i]) {
            ap_assert(b, f->name, "出栈", r, f->restored[i] ? +1 : -1, origin); n++;
        }
    }
    if (f->have_ret) {
        ap_assert(b, f->name, "栈平衡", "是", f->rsp_at_ret == 0 ? +1 : -1, origin); n++;
        if (f->rsp_at_ret != 0) {
            snprintf(num, sizeof(num), "%d",
                     f->rsp_at_ret < 0 ? -f->rsp_at_ret : f->rsp_at_ret);
            ap_assert(b, f->name, "栈差", num, +1, origin); n++;
        }
    }
    if (f->bad_call > 0) {
        ap_assert(b, f->name, "失齐于", "调用点", +1, origin); n++;
    }
    return n;
}

/* 逐行扫过 .s，识别函数边界并记账 */
static int ap_scan(Brain *b, const char *path, ApFn *fns, int cap, int *fn_n)
{
    FILE *fp = fopen(path, "r");
    (void)b;
    char line[AP_LINE_CAP];
    char pending[AP_SYM_CAP] = "";
    ApFn *cur = NULL;
    int lineno = 0, n = 0;

    if (!fp) { fprintf(stderr, "[审计] 打不开文件: %s\n", path); return -1; }

    while (fgets(line, sizeof(line), fp)) {
        char work[AP_LINE_CAP];
        size_t L;
        lineno++;
        snprintf(work, sizeof(work), "%s", line);
        ap_trim(work);
        if (!work[0]) continue;

        /* .type name, @function —— 先记下，等它的标号出现再开函数 */
        if (strncmp(work, ".type", 5) == 0 && strstr(work, "@function")) {
            char *nm = work + 5;
            char *comma;
            while (*nm && isspace((unsigned char)*nm)) nm++;
            comma = strchr(nm, ',');
            if (comma) *comma = '\0';
            snprintf(pending, sizeof(pending), "%.40s", nm);
            continue;
        }
        if (strncmp(work, ".size", 5) == 0) { cur = NULL; continue; }
        if (work[0] == '.') continue;                  /* 其余指示符一律跳过 */

        L = strlen(work);
        if (work[L - 1] == ':') {                      /* 标号 */
            char label[AP_SYM_CAP];
            snprintf(label, sizeof(label), "%.40s", work);
            label[L - 1] = '\0';
            if (label[0] == '.' ) continue;            /* .L3 局部标号 */
            if (strncmp(label, ".L", 2) == 0) continue;
            /* 函数入口：显式 .type 声明过的，或列首且不是局部标号的 */
            if (pending[0] && strcmp(pending, label) == 0) {
                if (n < cap) { ap_fn_reset(&fns[n], label, lineno); cur = &fns[n]; n++; }
                pending[0] = '\0';
                continue;
            }
            if (!cur && n < cap) {                     /* 无 .type 的手写汇编 */
                ap_fn_reset(&fns[n], label, lineno);
                cur = &fns[n];
                n++;
            }
            continue;
        }

        if (cur) ap_step(cur, work, lineno);
    }
    fclose(fp);
    *fn_n = n;
    return 0;
}

/* ---------------- 判词 ---------------- */

typedef struct {
    char s[8][160];
    int  n;
} ApSym;

static void ap_sym_add(ApSym *y, const char *fmt, const char *a, int v)
{
    if (y->n >= 8) return;
    if (a) snprintf(y->s[y->n], sizeof(y->s[y->n]), fmt, a);
    else   snprintf(y->s[y->n], sizeof(y->s[y->n]), fmt, v);
    y->n++;
}

/* 收集一个函数的"症状"，只据机械状态，不据结论——
 * 结论由引擎给，判词只是把观察写成文言。 */
static void ap_symptoms(const ApFn *f, ApSym *y)
{
    int i;
    memset(y, 0, sizeof(*y));
    for (i = 0; i < AP_NREG; i++) {
        if (!f->written[i] || f->saved[i]) continue;
        ap_sym_add(y, "覆 %s 之旧而未先存其值", AP_CS_REG[i], 0);
    }
    for (i = 0; i < AP_NREG; i++) {
        if (!f->saved[i] || f->restored[i]) continue;
        ap_sym_add(y, "存 %s 于栈而不复其初", AP_CS_REG[i], 0);
    }
    if (f->have_ret && f->rsp_at_ret != 0) {
        int d = f->rsp_at_ret < 0 ? -f->rsp_at_ret : f->rsp_at_ret;
        ap_sym_add(y, "举栈而不知收，反时遗 %d 字节于栈上", NULL, d);
    }
    if (f->bad_call > 0)
        ap_sym_add(y, "呼外时栈未十六之齐（%d 处）", NULL, f->bad_call);
}

static const Rule *ap_find_rule(const Brain *b, const char *id)
{
    int i;
    for (i = 0; i < b->rule_count; i++)
        if (strcmp(b->rules[i].rule_id, id) == 0) return &b->rules[i];
    return NULL;
}

static void ap_resolve(const int pat[3], const int *bind, int out[3])
{
    int k;
    for (k = 0; k < 3; k++) {
        if (AIC_IS_VAR(pat[k])) {
            int s = AIC_VAR_SLOT(pat[k]);
            out[k] = (bind && s >= 0 && s < AIC_BIND_CAP) ? bind[s] : 0;
        } else out[k] = pat[k];
        if (out[k] <= 0) out[k] = 0;
    }
}

/* 打印该函数相关的推理链（同规则同结论只打印一次） */
static void ap_chain(const Brain *b, int fid, const char *name, FILE *out)
{
    int i, p, k, shown = 0;
    char seen[64][64];
    int  seen_n = 0;

    for (i = 0; i < b->trace_count; i++) {
        const TraceStep *t = &b->trace[i];
        const Rule *r;
        char key[64], ctext[192], ptext[192];
    int  rt[3];
        int dup = 0;

        if (t->conclusion[0] != fid || t->fired_rule < 0) continue;
        if (t->fired_rule >= b->rule_count) continue;
        r = &b->rules[t->fired_rule];
        snprintf(key, sizeof(key), "%s#%d", r->rule_id, t->conclusion[2]);
        for (k = 0; k < seen_n; k++)
            if (strcmp(seen[k], key) == 0) { dup = 1; break; }
        if (dup) continue;
        if (seen_n < 64) snprintf(seen[seen_n++], sizeof(seen[0]), "%s", key);

        ap_tri_text(b, t->conclusion, ctext, sizeof(ctext));
        fprintf(out, "  %s\n", r->rule_id);
        for (p = 0; p < r->premise_count; p++) {
            int pol = r->premise_polarity[p] ? r->premise_polarity[p] : 1;
            ap_resolve(r->premises[p], t->bind, rt);
            ap_tri_text(b, rt, ptext, sizeof(ptext));
            fprintf(out, "      据 %s%s\n", ptext, pol < 0 ? "（已知不成立）" : "");
        }
        fprintf(out, "    => 推出 %s\n", ctext);
        shown++;
    }
    if (!shown)
        fprintf(out, "  （该函数未触发任何规则：观察不足或已合于约定）\n");
    (void)name;
}

/* ---------------- 对外入口 ---------------- */

int asm_probe_audit(Brain *b, const char *path, const char *outdir)
{
    ApFn fns[AP_MAX_FN];
    int fn_n = 0, i, j, verdict = 0;
    char origin[192], base[128];
    FILE *arc = NULL;
    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    char stamp[64] = "";

    if (!b || !path) return -1;
    ap_declare_abi(b);

    printf("\n========== 指令级审计：%s ==========\n", path);
    if (ap_scan(b, path, fns, AP_MAX_FN, &fn_n) != 0) return -1;
    if (fn_n == 0) {
        printf("未识别出任何函数（需要 .type <名>, @function 或列首标号）\n");
        return -1;
    }
    printf("[1] 解析：%d 个函数\n", fn_n);

    /* 先把全部观察投进去（含类型声明），再打印表格——
     * 否则声明日志会插在表格中间，读起来像流水账。 */
    for (i = 0; i < fn_n; i++) {
        char shortpath[96], fnbuf[AP_SYM_CAP];
        snprintf(shortpath, sizeof(shortpath), "%.95s", path);
        snprintf(fnbuf, sizeof(fnbuf), "%.40s", fns[i].name);
        snprintf(origin, sizeof(origin), "asm:%s/%s", shortpath, fnbuf);
        ap_emit(b, &fns[i], origin);
    }
    printf("\n[2] 寄存器状态推演（机械记账，不含判断）\n");
    for (i = 0; i < fn_n; i++) {
        printf("  %-14s 指令=%-3d 返回时rsp=%+d 调用=%d(未对齐%d)",
               fns[i].name, fns[i].instr,
               fns[i].have_ret ? fns[i].rsp_at_ret : 0,
               fns[i].calls, fns[i].bad_call);
        for (j = 0; j < AP_NREG; j++)
            if (fns[i].written[j])
                printf(" 覆写:%s%s", AP_CS_REG[j], fns[i].saved[j] ? "(已存)" : "(未存)");
        printf("\n");
    }

    engine_think(b, 32);

    snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d",
             tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday,
             tmv->tm_hour, tmv->tm_min);

    if (outdir && outdir[0]) {
        snprintf(base, sizeof(base), "%s", path);
        {
            char *slash = strrchr(base, '/');
            if (slash) memmove(base, slash + 1, strlen(slash));
        }
        {
            char arcpath[512];
            snprintf(arcpath, sizeof(arcpath), "%s/%s.txt", outdir, base);
            arc = fopen(arcpath, "w");
            if (arc)
                fprintf(arc, "案：%s\n时：%s\n器：aic_seed audit（纯符号引擎；无权重、无梯度、无概率）\n\n",
                        base, stamp);
        }
    }

    for (i = 0; i < fn_n; i++) {
        int fid = engine_sym_find(b, fns[i].name);
        ApSym y;
        char txt[512];
        int bad;

        ap_symptoms(&fns[i], &y);
        {
            int vt[3];
            vt[0] = fid;
            vt[1] = engine_sym_find(b, "存在");
            vt[2] = engine_sym_find(b, "致命缺陷");
            bad = (fid > 0 && vt[1] > 0 && vt[2] > 0 &&
                   engine_fact_exists(b, vt, 1));
        }

        printf("\n[3] 函数 %s 的推演链\n", fns[i].name);
        ap_chain(b, fid, fns[i].name, stdout);

        /* 判词：症状用文言陈述，结论一律以引擎是否推出为准 */
        txt[0] = '\0';
        if (!bad) {
            snprintf(txt, sizeof(txt), "无违于 System V 之约，可也。");
        } else {
            size_t used = 0;
            for (j = 0; j < y.n && used + 4 < sizeof(txt); j++)
                used += (size_t)snprintf(txt + used, sizeof(txt) - used,
                                         "%s%s", j ? "；" : "", y.s[j]);
            snprintf(txt + used, sizeof(txt) - used,
                     "。凡此皆戾于 System V 之约，故判为致命之疾。");
            verdict++;
        }
        printf("\n[4] 判曰：%s\n", txt);

        if (arc) {
            fprintf(arc, "【函数 %s】\n【观察】\n", fns[i].name);
            fprintf(arc, "  指令 %d 条；返回时栈偏移 %+d；调用 %d 处，未对齐 %d 处\n",
                    fns[i].instr, fns[i].have_ret ? fns[i].rsp_at_ret : 0,
                    fns[i].calls, fns[i].bad_call);
            for (j = 0; j < AP_NREG; j++)
                if (fns[i].written[j])
                    fprintf(arc, "  覆写 %%%s：%s；入栈 %s\n", AP_CS_REG[j],
                            fns[i].written[j] ? "是" : "否",
                            fns[i].saved[j] ? "是" : "否");
            fprintf(arc, "\n【推演】\n");
            ap_chain(b, fid, fns[i].name, arc);
            fprintf(arc, "\n【判曰】\n  %s\n\n", txt);
        }
    }

    if (arc) {
        const Rule *vr = ap_find_rule(b, "R_ABI_VERDICT");
        char cls[1024];
        if (vr && nlg_rule_classic(b, vr, cls, sizeof(cls)) == 0)
            fprintf(arc, "【铭曰】\n  %s\n", cls);
        fprintf(arc, "\n（此卷由 aic_seed 生成：事实来自寄存器记账，结论来自规则链，"
                     "逐条可复核。）\n");
        fclose(arc);
        printf("\n[5] 卷宗已归档：%s/%s.txt\n", outdir, base);
    }

    printf("\n审计结论：%d 个函数中 %d 个存在致命缺陷\n", fn_n, verdict);
    return verdict;
}
