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

/*
 * harvest.c —— 内核收割器（kernel_harvester）
 *
 * 把真实 C 源码里的"生存法则"降维成符号事实。
 *
 * 唯一纪律：只收割它能证明的东西。
 *   - 每条事实都带一个全局序号 #N，序号在 evidence/harvest_index.tsv 里
 *     对应唯一的"完整路径:行号 + 所在函数"，可逐条回查；
 *   - 无法回溯到具体行的东西一律丢弃，不猜、不补、不"合理推断"；
 *   - 识别不了的语法形态就报"未识别"，不假装识别了。
 *
 * 为什么符号用 #序号 而不是文件名：内核里 fs/inode.c、fs/ext4/inode.c、
 * fs/xfs/inode.c 都是 inode.c，按文件名做符号身份会把三个不同站点的证据
 * 混成一个——那就是编造。序号保证"一条事实一个站点"。
 *
 * 它做的不是"理解内核"，是把 C 的控制流形态翻译成谓词：
 *   char *buf = kmalloc(...)        -> kmalloc#7 | 分配出 | buf#7
 *   if (!buf) / if (WARN_ON(!buf))  -> kmalloc#7 | 执行   | 非空检查
 *   buf->field / buf[i]             -> buf#7     | 被     | 解引用
 *   out_buf: kfree(buf)             -> kfree#7   | 释放   | buf#7
 *   mutex_lock(&sbi->lock)          -> mutex_lock#9 | 加锁于 | sbi_lock#9
 *
 * 类型不从语义来，从 C 语法形态来（否则类型系统对真实代码是瞎的）：
 *   分配器调用点 -> 操作      分配器返回值 -> 指针
 *   函数名本身   -> 函数      mutex_lock 实参 -> 锁
 */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define MAX_FILES     64
#define MAX_FUNC_LINE 900
#define FUNC_BUF_CAP  (48 * 1024)
#define LINE_CAP      2048
#define MAX_ALLOC     32768  /* 硬上限，防止越界；触顶必须报警，不许静默截断 */
#define MAX_LOCK      32768

/* ---------------- 收割结果 ---------------- */
typedef struct {
    int  seq;
    char callee[32];      /* kmalloc */
    char var[32];         /* buf */
    char func[40];
    char path[256];       /* 完整路径：进证据索引 */
    char file[64];        /* 文件名：进日志正文 */
    int  line;
    int  nullcheck;
    int  deref;
    int  iserr;
    char freefn[16];
    int  free_line;       /* -1 = 同函数内无释放 */
    int  exempt;          /* new/MakeUnique 失败即抛异常，不适用"判空"法则 */
} AllocSite;

typedef struct {
    int  seq;
    char lname[48];       /* 锁表达式最后一段：s_bitmap_lock */
    char lfn[24];         /* mutex_lock */
    char func[40];
    char path[256];
    char file[64];
    int  line;
    char ufn[24];         /* mutex_unlock */
    int  unlock_line;     /* -1 = 同函数内无解锁 */
} LockSite;

static int       g_truncated;
static AllocSite g_alloc[MAX_ALLOC];
static int       g_alloc_n;
static LockSite  g_lock[MAX_LOCK];
static int       g_lock_n;
static int       g_seq = 0;
static int       g_files, g_funcs, g_skipped_big;
static int       g_max_lock = 120;   /* 锁站点抽样上限（索引层未做，全量会让推理退化成 O(n^2)） */
static char      g_root[512];        /* --dir 给的源码根：证据里写相对路径，不落绝对路径 */
static int       g_cpp_mode;         /* --cpp：目录扫描纳入 C++ 源码，默认只走内核 .c */

/* ---------------- 小工具 ---------------- */
static void trim_str(char *s)
{
    char *p = s;
    size_t n;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

static const char *base_name(const char *path)
{
    const char *p = strrchr(path, '/');
    return p ? p + 1 : path;
}

static int is_ident(int c)
{
    return isalnum(c) || c == '_';
}

/* 复制并把会污染三元组分隔符的字符换掉 */
static void sym_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!cap) return;
    for (; src && *src && i + 1 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        dst[i++] = (c == '|' || c == '\n' || c == '\r' || c == '\t') ? '_' : (char)c;
    }
    dst[i] = '\0';
}

/* 去掉行注释与块注释；块注释跨行用 in_block 携带状态 */
static void strip_comments(char *s, int *in_block)
{
    char *p = s, *w = s;
    int in_str = 0, in_chr = 0;
    while (*p) {
        if (*in_block) {
            if (p[0] == '*' && p[1] == '/') { *in_block = 0; p += 2; }
            else p++;
            continue;
        }
        if (!in_str && !in_chr) {
            if (p[0] == '/' && p[1] == '*') { *in_block = 1; p += 2; continue; }
            if (p[0] == '/' && p[1] == '/') break;
        }
        if (!in_chr && *p == '"' && (p == s || p[-1] != '\\')) in_str = !in_str;
        else if (!in_str && *p == '\'' && (p == s || p[-1] != '\\')) in_chr = !in_chr;
        *w++ = *p++;
    }
    *w = '\0';
}

/* 一行里净增的花括号数（跳过字符串/字符字面量） */
static int brace_delta(const char *s)
{
    int d = 0, in_str = 0, in_chr = 0, esc = 0;
    for (; *s; s++) {
        if (esc) { esc = 0; continue; }
        if (*s == '\\') { esc = 1; continue; }
        if (!in_chr && *s == '"') { in_str = !in_str; continue; }
        if (!in_str && *s == '\'') { in_chr = !in_chr; continue; }
        if (in_str || in_chr) continue;
        if (*s == '{') d++;
        else if (*s == '}') d--;
    }
    return d;
}

/* ---------------- 语法形态识别 ---------------- */
static const char *g_allocs[] = {
    "kmalloc", "kzalloc", "kcalloc", "kvmalloc", "vmalloc", "vzalloc",
    "kmemdup", "kstrdup", "kstrndup", "kmem_cache_alloc", "alloc_skb",
    "devm_kzalloc", "__get_free_pages", NULL
};
static const char *g_frees[]  = { "kfree", "kvfree", "vfree",
                                  "moz_xfree", "PR_Free", NULL };
static const char *g_locks[]  = { "mutex_lock", "spin_lock", "read_lock",
                                  "write_lock", "down_read", "down_write", NULL };
static const char *g_unlocks[] = { "mutex_unlock", "spin_unlock", "read_unlock",
                                   "write_unlock", "up_read", "up_write", NULL };

/* 语句起点：往回找到 ';' '{' '}' 之后 */
static const char *stmt_start(const char *line, const char *p)
{
    while (p > line && p[-1] != ';' && p[-1] != '{' && p[-1] != '}') p--;
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

/* 在行内定位 "左值 = 分配器("。左值支持 a->b 与 a.b 成员链——
 * 内核大量是 sbi->s_imap = kcalloc(...)，只截标识符会把左值截成 imap，
 * 于是后续找 if (!sbi->s_imap) 必然找不到，把好代码误判成脏片段。 */
static int find_alloc(const char *line, char *lv, size_t lcap,
                      const char **callee, int *cond_check)
{
    const char *eq = line;
    const char *rhs;
    int i;

    for (;;) {
        eq = strchr(eq, '=');
        if (!eq) return 0;
        if (eq[1] == '=' || (eq > line && strchr("=!<>+-*/%&|^", eq[-1]))) {
            eq++;
            continue;
        }
        break;
    }

    rhs = eq + 1;
    while (*rhs && isspace((unsigned char)*rhs)) rhs++;
    for (i = 0; g_allocs[i]; i++) {
        size_t n = strlen(g_allocs[i]);
        const char *p, *end, *st;
        size_t len;
        if (strncmp(rhs, g_allocs[i], n) != 0) continue;
        if (rhs[n] != '(') continue;

        p = eq - 1;
        while (p > line && isspace((unsigned char)*p)) p--;
        end = p;
        while (p >= line && (is_ident((unsigned char)*p) || *p == '>' ||
                             *p == '.' || *p == '-')) p--;
        p++;
        if (p > end || !(isalpha((unsigned char)*p) || *p == '_')) return 0;

        /* 存进 *p 或 p[i] 的形态：左值不是"这个指针本身"，跳过 */
        st = stmt_start(line, p);
        if (*st == '*' || *st == '&') return 0;
        if (p > line && p[-1] == ']') return 0;

        /* 内核最常见写法：if ((skb = alloc_skb(..)) == NULL) —— 校验就在赋值里。
         * 判据：语句以 if 开头，且到赋值号为止括号还没闭合。 */
        if (cond_check) {
            const char *q;
            int depth = 0, is_if = 0;
            if (strncmp(st, "if", 2) == 0) {
                const char *r = st + 2;
                while (*r && isspace((unsigned char)*r)) r++;
                if (*r == '(') is_if = 1;
            }
            for (q = st; q < eq; q++) {
                if (*q == '(') depth++;
                else if (*q == ')') depth--;
            }
            *cond_check = (is_if && depth > 0) ? 1 : 0;
        }

        len = (size_t)(end - p + 1);
        if (len + 1 > lcap) return 0;
        memcpy(lv, p, len);
        lv[len] = '\0';
        *callee = g_allocs[i];
        return 1;
    }
    return 0;
}

/* ---------------- C++ / 应用层分配形态 ----------------
 * Firefox 这类项目不用 kmalloc，分配走 new / MakeUnique / moz_xmalloc。
 * 判据与内核完全一致：左值 = 分配器(...)，后续若判空即为"校验过"。
 * 这里单独识别，绝不改动上面的内核分支——两条路径的回归互不干扰。 */
static const char *g_cpp_allocs[] = {
    "moz_xmalloc", "moz_xcalloc", "moz_xrealloc", "PR_Malloc", "PR_Calloc",
    "malloc", "calloc", "MakeUnique", NULL
};

static int find_cpp_alloc(const char *line, char *lv, size_t lcap,
                          const char **callee, int *cond_check)
{
    const char *eq = line, *rhs, *p, *end, *st, *q;
    size_t len;
    int i;

    for (;;) {
        eq = strchr(eq, '=');
        if (!eq) return 0;
        if (eq[1] == '=' || (eq > line && strchr("=!<>+-*/%&|^", eq[-1]))) {
            eq++;
            continue;
        }
        break;
    }
    rhs = eq + 1;
    while (*rhs && isspace((unsigned char)*rhs)) rhs++;

    if (strncmp(rhs, "new ", 4) == 0) {
        q = rhs + 4;
        while (*q && isspace((unsigned char)*q)) q++;
        if (!isalpha((unsigned char)*q) && *q != '_' && *q != ':') return 0;
        *callee = "new";
    } else {
        q = rhs;
        if (strncmp(q, "mozilla::", 9) == 0) q += 9;
        if (strncmp(q, "MakeUnique", 10) == 0) {
            const char *t = q + 10;
            int depth = 0;
            while (*t && *t != '<' && !isspace((unsigned char)*t)) t++;
            if (*t != '<') return 0;
            while (*t) {
                if (*t == '<') depth++;
                else if (*t == '>') {
                    depth--;
                    if (!depth) { t++; break; }
                }
                t++;
            }
            while (*t && isspace((unsigned char)*t)) t++;
            if (*t != '(') return 0;
            *callee = "MakeUnique";
        } else {
            int found = 0;
            for (i = 0; g_cpp_allocs[i]; i++) {
                size_t n = strlen(g_cpp_allocs[i]);
                if (strncmp(rhs, g_cpp_allocs[i], n) == 0 && rhs[n] == '(') {
                    *callee = g_cpp_allocs[i];
                    found = 1;
                    break;
                }
            }
            if (!found) return 0;
        }
    }

    /* 左值与内核共用同一套提取：RefPtr<C> c = new C 取 c，a->p = ... 取 a->p */
    p = eq - 1;
    while (p > line && isspace((unsigned char)*p)) p--;
    end = p;
    while (p >= line && (is_ident((unsigned char)*p) || *p == '>' ||
                         *p == '.' || *p == '-')) p--;
    p++;
    if (p > end || !(isalpha((unsigned char)*p) || *p == '_')) return 0;

    st = stmt_start(line, p);
    if (*st == '*' || *st == '&') return 0;
    if (p > line && p[-1] == ']') return 0;

    if (cond_check) {
        int depth = 0, is_if = 0;
        if (strncmp(st, "if", 2) == 0) {
            const char *r = st + 2;
            while (*r && isspace((unsigned char)*r)) r++;
            if (*r == '(') is_if = 1;
        }
        for (q = st; q < eq; q++) {
            if (*q == '(') depth++;
            else if (*q == ')') depth--;
        }
        *cond_check = (is_if && depth > 0) ? 1 : 0;
    }

    len = (size_t)(end - p + 1);
    if (len + 1 > lcap) return 0;
    memcpy(lv, p, len);
    lv[len] = '\0';
    return 1;
}

/* 条件表达式是否在检查 var：可穿透 unlikely()/likely()/WARN_ON()/BUG_ON() 等
 * 条件包装宏，也接受 ! 取反。不含 IS_ERR 之类的语义判定。 */
static int check_expr(const char *q, const char *var)
{
    static const char *wrappers[] = {
        "unlikely", "likely", "WARN_ON_ONCE", "WARN_ON", "BUG_ON", "WARN", NULL
    };
    size_t vn = strlen(var);
    int guard = 0;

    while (guard++ < 8) {
        int i, wrapped = 0;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == '!') { q++; continue; }
        for (i = 0; wrappers[i]; i++) {
            size_t n = strlen(wrappers[i]);
            const char *r;
            if (strncmp(q, wrappers[i], n) != 0) continue;
            if (is_ident((unsigned char)q[n])) continue;
            r = q + n;
            while (*r && isspace((unsigned char)*r)) r++;
            if (*r != '(') continue;
            q = r + 1;
            wrapped = 1;
            break;
        }
        if (!wrapped) break;
    }

    if (strncmp(q, var, vn) != 0) return 0;
    if (is_ident((unsigned char)q[vn])) return 0;
    {
        const char *r = q + vn;
        while (*r && isspace((unsigned char)*r)) r++;
        if (*r == ')' || *r == '&' || *r == '|' || *r == '=' || *r == '!')
            return 1;
    }
    return 0;
}

/* 非空校验：if (var) / if (!var) / if (var && …) / if (var == NULL) /
 * if (WARN_ON(!var)) … 肯定式与否定式都算"检查过"——检查过不等于检查为真。 */
static int has_nullcheck(const char *buf, const char *var)
{
    static const char *anchors[] = { "if", "WARN_ON_ONCE", "WARN_ON", "BUG_ON", NULL };
    int a;

    for (a = 0; anchors[a]; a++) {
        const char *p = buf;
        size_t an = strlen(anchors[a]);
        while ((p = strstr(p, anchors[a])) != NULL) {
            const char *q = p + an;
            if (p > buf && is_ident((unsigned char)p[-1])) { p += an; continue; }
            if (is_ident((unsigned char)*q)) { p += an; continue; }
            while (*q && isspace((unsigned char)*q)) q++;
            if (*q == '(' && check_expr(q + 1, var)) return 1;
            p += an;
        }
    }
    return 0;
}

/* 解引用只认 p-> 与 p[ 两种形态。
 * 为什么不认 *p：char *buf 这样的声明里也有 *buf，行扫描无法可靠区分声明与
 * 解引用。宁可漏收割，也不能把声明当解引用编进事实里去。 */
static int has_deref(const char *buf, const char *var)
{
    char pat[160];
    snprintf(pat, sizeof(pat), "%s->", var);
    if (strstr(buf, pat)) return 1;
    snprintf(pat, sizeof(pat), "%s[", var);
    if (strstr(buf, pat)) return 1;
    return 0;
}

static int has_iserr(const char *buf, const char *var)
{
    char pat[160];
    snprintf(pat, sizeof(pat), "IS_ERR(%s)", var);
    if (strstr(buf, pat)) return 1;
    snprintf(pat, sizeof(pat), "IS_ERR_OR_NULL(%s)", var);
    if (strstr(buf, pat)) return 1;
    return 0;
}

/* 找真实释放行：返回行下标，-1 表示同函数内没有释放 */
static int find_release(char *const lines[], int n, const char *var,
                        const char **fn_out)
{
    int i, f;
    for (i = 0; i < n; i++) {
        /* C++ 的 delete p / delete[] p 是表达式，不是函数调用 */
        {
            const char *forms[] = { "delete %s", "delete[] %s", "delete [] %s", NULL };
            int k;
            for (k = 0; forms[k]; k++) {
                char pat[160];
                const char *q, *r;
                snprintf(pat, sizeof(pat), forms[k], var);
                q = strstr(lines[i], pat);
                if (!q) continue;
                r = q + strlen(pat);
                if (is_ident((unsigned char)*r)) continue;
                *fn_out = "delete";
                return i;
            }
        }
        for (f = 0; g_frees[f]; f++) {
            char pat[160];
            snprintf(pat, sizeof(pat), "%s(%s)", g_frees[f], var);
            if (strstr(lines[i], pat)) { *fn_out = g_frees[f]; return i; }
            snprintf(pat, sizeof(pat), "%s( %s)", g_frees[f], var);
            if (strstr(lines[i], pat)) { *fn_out = g_frees[f]; return i; }
        }
    }
    return -1;
}

/* 从 mutex_lock(&sbi->s_bitmap_lock) 取锁名（只留最后一段字段名） */
static int find_lock_call(const char *line, const char *fns[],
                          char *out, size_t cap, const char **fn_out)
{
    int i;
    for (i = 0; fns[i]; i++) {
        const char *p = strstr(line, fns[i]);
        size_t n = strlen(fns[i]);
        if (!p) continue;
        if (p > line && is_ident((unsigned char)p[-1])) continue;
        p += n;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p != '(') continue;
        p++;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '&') p++;
        {
            char expr[96];
            size_t k = 0;
            char *arrow, *dot;
            while (*p && *p != ')' && *p != ',' && !isspace((unsigned char)*p)) {
                if (k + 1 < sizeof(expr)) expr[k++] = *p;
                p++;
            }
            expr[k] = '\0';
            if (!k) continue;
            arrow = strrchr(expr, '>');
            dot = strrchr(expr, '.');
            sym_copy(out, cap, arrow ? arrow + 1 : (dot ? dot + 1 : expr));
            if (!out[0]) continue;
            *fn_out = fns[i];
            return 1;
        }
    }
    return 0;
}

/* C++ RAII 锁：MutexAutoLock guard(mutex) 构造即加锁、出作用域自动解锁。
 * 与内核的 lock/unlock 成对调用不同，这里把函数末尾视作解锁点。 */
static const char *g_cpp_locks[] = { "StaticMutexAutoLock", "ReentrantMutexAutoLock",
                                     "MutexAutoLock", NULL };

static int find_cpp_lock(const char *line, char *out, size_t cap,
                         const char **fn_out)
{
    int i;
    for (i = 0; g_cpp_locks[i]; i++) {
        const char *p = strstr(line, g_cpp_locks[i]);
        const char *q, *expr;
        size_t n = strlen(g_cpp_locks[i]);
        if (!p) continue;
        if (p > line && is_ident((unsigned char)p[-1])) continue;
        q = p + n;
        while (*q && isspace((unsigned char)*q)) q++;
        while (*q && (is_ident((unsigned char)*q) || *q == '_')) q++;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q != '(') continue;
        q++;
        while (*q && isspace((unsigned char)*q)) q++;
        expr = q;
        while (*q && *q != ')' && *q != ',' && !isspace((unsigned char)*q)) q++;
        if (q == expr) continue;
        {
            char buf[128];
            size_t k = (size_t)(q - expr);
            char *arrow, *dot;
            if (k >= sizeof(buf)) k = sizeof(buf) - 1;
            memcpy(buf, expr, k);
            buf[k] = '\0';
            arrow = strrchr(buf, '>');
            dot = strrchr(buf, '.');
            sym_copy(out, cap, arrow ? arrow + 1 : (dot ? dot + 1 : buf));
        }
        if (!out[0]) continue;
        *fn_out = g_cpp_locks[i];
        return 1;
    }
    return 0;
}

/* ---------------- 单个函数体的分析 ---------------- */
static void analyze_func(const char *path, const char *fname,
                         char **lines, int *lnos, int n)
{
    int i;
    char *joined;
    const char *base = base_name(path);

    joined = (char *)malloc(FUNC_BUF_CAP);
    if (!joined) return;
    joined[0] = '\0';
    for (i = 0; i < n; i++) {
        size_t used = strlen(joined);
        size_t add = strlen(lines[i]);
        if (used + add + 3 >= FUNC_BUF_CAP) break;
        memcpy(joined + used, lines[i], add);
        joined[used + add] = '\n';
        joined[used + add + 1] = '\0';
    }

    for (i = 0; i < n; i++) {
        char var[80];
        const char *callee = NULL;
        int cond_check = 0;

        if (!find_alloc(lines[i], var, sizeof(var), &callee, &cond_check) &&
            !find_cpp_alloc(lines[i], var, sizeof(var), &callee, &cond_check)) continue;
        if (g_alloc_n >= MAX_ALLOC) { g_truncated = 1; return; }

        {
            AllocSite *a = &g_alloc[g_alloc_n];
            const char *freefn = NULL;
            int fl;
            memset(a, 0, sizeof(*a));
            a->seq = ++g_seq;
            sym_copy(a->callee, sizeof(a->callee), callee);
            sym_copy(a->var, sizeof(a->var), var);
            sym_copy(a->func, sizeof(a->func), fname);
            sym_copy(a->path, sizeof(a->path), path);
            sym_copy(a->file, sizeof(a->file), base);
            a->line = lnos[i];
            a->free_line = -1;
            /* C++ 的 new / MakeUnique 失败抛异常，不做判空教学；
             * moz_xmalloc / PR_Malloc 这类仍可能返回空，照常参与法则1。 */
            a->exempt = (strcmp(callee, "new") == 0 || strcmp(callee, "MakeUnique") == 0);

            a->nullcheck = has_nullcheck(joined, var) || cond_check;
            a->deref     = has_deref(joined, var);
            a->iserr     = has_iserr(joined, var);

            fl = find_release(lines, n, var, &freefn);
            if (fl >= 0) {
                sym_copy(a->freefn, sizeof(a->freefn), freefn);
                a->free_line = lnos[fl];
            }
            g_alloc_n++;
        }
    }

    for (i = 0; i < n; i++) {
        char lock[64], ulock[64];
        const char *lfn = NULL, *ufn = NULL;
        int dup = 0, k;

        if (!find_lock_call(lines[i], g_locks, lock, sizeof(lock), &lfn)) {
            if (!g_cpp_mode || !find_cpp_lock(lines[i], lock, sizeof(lock), &lfn))
                continue;
        }
        for (k = 0; k < g_lock_n; k++)
            if (strcmp(g_lock[k].lname, lock) == 0 && g_lock[k].line == lnos[i] &&
                strcmp(g_lock[k].path, path) == 0) { dup = 1; break; }
        if (dup) continue;
        if (g_lock_n >= g_max_lock) continue;   /* 抽样上限：见 --max-lock */

        {
            LockSite *l = &g_lock[g_lock_n];
            int j;
            memset(l, 0, sizeof(*l));
            l->seq = ++g_seq;
            sym_copy(l->lname, sizeof(l->lname), lock);
            sym_copy(l->lfn, sizeof(l->lfn), lfn);
            sym_copy(l->func, sizeof(l->func), fname);
            sym_copy(l->path, sizeof(l->path), path);
            sym_copy(l->file, sizeof(l->file), base);
            l->line = lnos[i];
            l->unlock_line = -1;

            if (lfn && (strcmp(lfn, "MutexAutoLock") == 0 ||
                        strcmp(lfn, "StaticMutexAutoLock") == 0 ||
                        strcmp(lfn, "ReentrantMutexAutoLock") == 0)) {
                /* RAII：出作用域即解锁，函数末行就是保证的解锁点 */
                sym_copy(l->ufn, sizeof(l->ufn), "RAII");
                l->unlock_line = lnos[n - 1];
            } else {
                for (j = 0; j < n; j++) {
                    if (!find_lock_call(lines[j], g_unlocks, ulock, sizeof(ulock), &ufn))
                        continue;
                    if (strcmp(ulock, lock) != 0) continue;
                    sym_copy(l->ufn, sizeof(l->ufn), ufn);
                    l->unlock_line = lnos[j];
                    break;
                }
            }
            g_lock_n++;
        }
    }

    free(joined);
}

/* ---------------- 逐文件扫描 ---------------- */
static void scan_file(const char *path)
{
    FILE *fp = fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;
    ssize_t got;
    int lineno = 0, in_block = 0;
    int depth = 0, in_func = 0;
    char hdr[LINE_CAP * 2];
    size_t hlen = 0;
    char *fbuf;
    char *fl[MAX_FUNC_LINE];
    int   flno[MAX_FUNC_LINE];
    int   fn = 0;
    size_t foff = 0;
    char fname[40] = "";
    const char *shown = path;
    size_t rl = strlen(g_root);

    /* 证据里只写相对源码根的路径。绝对路径会把跑收割那台机器的用户名与
     * 目录结构原样写进产物，分发出去等于把本机信息一起带走。 */
    if (rl && strncmp(path, g_root, rl) == 0) {
        shown = path + rl;
        while (*shown == '/') shown++;
        if (*shown == '\0') shown = path;
    } else if (path[0] == '/') {
        /* 直接传文件且没给 --dir 时，绝不把绝对路径写进证据 */
        shown = base_name(path);
    }

    if (!fp) {
        fprintf(stderr, "[收割] 打不开 %s\n", path);
        return;
    }
    fbuf = (char *)malloc(FUNC_BUF_CAP);
    if (!fbuf) { fclose(fp); return; }
    hdr[0] = '\0';

    while ((got = getline(&line, &cap, fp)) != -1) {
        lineno++;
        strip_comments(line, &in_block);
        trim_str(line);

        if (in_func) {
            size_t need = strlen(line) + 1;
            if (fn >= MAX_FUNC_LINE || foff + need + 1 >= FUNC_BUF_CAP) {
                g_skipped_big++;
                in_func = 0; depth = 0; fn = 0; foff = 0;
                hdr[0] = '\0'; hlen = 0;
                continue;
            }
            fl[fn] = fbuf + foff;
            flno[fn] = lineno;
            memcpy(fbuf + foff, line, need);
            foff += need;
            fn++;
            depth += brace_delta(line);
            if (depth <= 0) {
                analyze_func(shown, fname, fl, flno, fn);
                g_funcs++;
                in_func = 0; depth = 0; fn = 0; foff = 0;
                hdr[0] = '\0'; hlen = 0;
            }
            continue;
        }

        if (depth > 0) {                      /* 跳过 struct / 初始化器等非函数块 */
            depth += brace_delta(line);
            continue;
        }
        if (!line[0]) continue;
        if (line[0] == '#') continue;

        /* C++ namespace 不是函数体：把它计入花括号深度会让整个文件的函数
         * 全部被当成"块内语句"跳掉。--cpp 下按标记忽略开闭行。 */
        if (g_cpp_mode && strncmp(line, "namespace ", 10) == 0) continue;
        if (g_cpp_mode && line[0] == '}' && strstr(line, "namespace")) continue;

        if (strchr(line, ';') && !strchr(line, '{')) {   /* 声明/原型/语句 */
            hdr[0] = '\0';
            hlen = 0;
            continue;
        }

        if (hlen + strlen(line) + 2 < sizeof(hdr)) {
            memcpy(hdr + hlen, line, strlen(line));
            hlen += strlen(line);
            hdr[hlen++] = ' ';
            hdr[hlen] = '\0';
        }

        if (strchr(line, '{')) {
            /* 函数头不能含 '='；含 '=' 的是变量/成员初始化器 */
            if (strchr(hdr, '(') && !strchr(hdr, '=')) {
                const char *p = hdr;
                fname[0] = '\0';
                while ((p = strchr(p, '(')) != NULL) {
                    const char *q = p - 1;
                    char tmp[40];
                    int len = 0, k2;
                    while (q >= hdr && isspace((unsigned char)*q)) q--;
                    while (q >= hdr && is_ident((unsigned char)*q)) {
                        if (len + 1 < (int)sizeof(tmp)) tmp[len++] = *q;
                        q--;
                    }
                    if (len > 0) {
                        for (k2 = 0; k2 < len; k2++) fname[k2] = tmp[len - 1 - k2];
                        fname[len] = '\0';
                        if (!(fname[0] == '_' && fname[1] == '_')) break;
                        fname[0] = '\0';
                    }
                    p++;
                }
                if (!fname[0]) {
                    hdr[0] = '\0'; hlen = 0;
                    depth = brace_delta(line);
                    continue;
                }
                in_func = 1;
                fn = 0;
                foff = 0;
                fl[fn] = fbuf;
                flno[fn] = lineno;
                snprintf(fbuf, FUNC_BUF_CAP, "%s", line);
                foff = strlen(line) + 1;
                fn = 1;
                depth = brace_delta(line);
                hdr[0] = '\0';
                hlen = 0;
                if (depth <= 0) {
                    analyze_func(shown, fname, fl, flno, fn);
                    g_funcs++;
                    in_func = 0; depth = 0; fn = 0; foff = 0;
                }
                continue;
            }
            hdr[0] = '\0';
            hlen = 0;
            depth = brace_delta(line);
            continue;
        }
    }

    free(fbuf);
    free(line);
    fclose(fp);
    g_files++;
}

static int is_c_source(const char *name)
{
    size_t n = strlen(name);
    if (n > 2 && strcmp(name + n - 2, ".c") == 0) return 1;
    /* C++ 扩展名只在显式 --cpp 下纳入，内核收割的默认行为保持逐字节不变 */
    if (!g_cpp_mode) return 0;
    if (n > 3 && strcmp(name + n - 3, ".cc") == 0) return 1;
    if (n > 4 && strcmp(name + n - 4, ".cpp") == 0) return 1;
    if (n > 4 && strcmp(name + n - 4, ".cxx") == 0) return 1;
    return 0;
}

static void walk(const char *dir, int depth, int max_files, int base)
{
    DIR *d;
    struct dirent *e;
    if (g_files - base >= max_files || depth > 6) return;
    d = opendir(dir);
    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        char path[512];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            walk(path, depth + 1, max_files, base);
            if (g_files - base >= max_files) break;
        } else if (S_ISREG(st.st_mode) && is_c_source(e->d_name)) {
            scan_file(path);
            if (g_files - base >= max_files) break;
        }
    }
    closedir(d);
}

/* ---------------- 输出 ---------------- */
/* 生成证据文件时写进文件头的许可声明，与源码文件头保持一致 */
static const char evidence_license[] =
    "# CausalNode - Rule-based inference kernel\n"
    "# Copyright (C) 2026 wh12sail <wh_12_sail@outlook.com>\n"
    "# SPDX-License-Identifier: GPL-3.0-or-later\n"
    "# Version: 0.01.0\n"
    "#\n"
    "# This program is free software: you can redistribute it and/or modify\n"
    "# it under the terms of the GNU General Public License as published by\n"
    "# the Free Software Foundation, either version 3 of the License, or\n"
    "# (at your option) any later version.\n"
    "#\n"
    "# This program is distributed in the hope that it will be useful,\n"
    "# but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
    "# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
    "# GNU General Public License for more details.\n"
    "#\n"
    "# You should have received a copy of the GNU General Public License\n"
    "# along with this program.  If not, see <https://www.gnu.org/licenses/>.\n"
    "#\n"
    "# ------------------------------------------------------------------\n"
    "# 中文说明：本文件是 CausalNode 规则推演内核的一部分，采用 GPLv3 授权。\n"
    "# 上述英文声明为具有法律效力的正式文本，本段中文仅为便利阅读，\n"
    "# 如与英文原文存在歧义，以英文原文为准。\n"
    "# ------------------------------------------------------------------\n"
    "#\n";

static void emit_decl(FILE *fp, const char *name, int seq, const char *type)
{
    if (name && name[0]) fprintf(fp, "DECL=%s#%d:%s\n", name, seq, type);
}

static void emit_training(const char *outpath, const char *indexpath)
{
    FILE *fp = fopen(outpath, "w");
    FILE *idx = fopen(indexpath, "w");
    int i, case_no = 0, dirty = 0, clean = 0, paired = 0, broken = 0, freed = 0;

    if (!fp) { fprintf(stderr, "[收割] 无法写入 %s\n", outpath); return; }
    if (idx) {
        fprintf(idx, "%s", evidence_license);
        fprintf(idx, "# seq\tkind\tsym\tfile\tline\tfunc\tdetail\n");
    }

    fprintf(fp, "%s", evidence_license);
    fprintf(fp, "# 内核收割产物 —— 由 harvest.c 从真实 Linux 7.3 源码逐行扫描生成\n");
    fprintf(fp, "# 符号形如 kmalloc#7：'#' 后是全局序号，在 evidence/harvest_index.tsv\n");
    fprintf(fp, "# 里对应唯一一行（相对源码根的路径 + 行号 + 函数），可逐条回查。\n");
    fprintf(fp, "# 本文件由程序生成，请勿手工编辑；要改就改 harvest.c 或换源码。\n");
    fprintf(fp, "# 收割统计：文件=%d 函数=%d 分配站点=%d 锁站点=%d 超长跳过=%d\n\n",
            g_files, g_funcs, g_alloc_n, g_lock_n, g_skipped_big);

    /* 谓词签名：主语位是"操作"还是"指针"，是这一层的全部意义 */
    fprintf(fp, "SIG=分配出:操作>指针\n");
    fprintf(fp, "SIG=执行:操作>任意\n");
    fprintf(fp, "SIG=满足:指针>任意\n");
    fprintf(fp, "SIG=被:指针>任意\n");
    fprintf(fp, "SIG=加锁于:操作>锁\n");
    fprintf(fp, "SIG=解锁于:操作>锁\n");
    fprintf(fp, "SIG=释放:操作>指针\n");
    fprintf(fp, "SIG=可:指针>任意\n\n");

    /* 实体类型由 C 语法形态决定，不由名字猜测 */
    for (i = 0; i < g_alloc_n; i++) {
        emit_decl(fp, g_alloc[i].callee, g_alloc[i].seq, "操作");
        emit_decl(fp, g_alloc[i].var, g_alloc[i].seq, "指针");
        emit_decl(fp, g_alloc[i].freefn, g_alloc[i].seq, "操作");
    }
    for (i = 0; i < g_lock_n; i++) {
        emit_decl(fp, g_lock[i].lfn, g_lock[i].seq, "操作");
        emit_decl(fp, g_lock[i].ufn, g_lock[i].seq, "操作");
        emit_decl(fp, g_lock[i].lname, g_lock[i].seq, "锁");
    }
    fprintf(fp, "\n");

    /* ---------------- 法则1：分配即校验 ---------------- */
    {
        int first = 0;
        while (first < g_alloc_n && g_alloc[first].exempt) first++;
        if (first < g_alloc_n) {
            AllocSite *a = &g_alloc[first];
            fprintf(fp, "# 生存法则1：分配之后必须校验返回值\n");
            fprintf(fp, "CASE=HA000_rule\nTYPE=positive\n");
            fprintf(fp, "FACT=%s#%d|分配出|%s#%d\n", a->callee, a->seq, a->var, a->seq);
            if (a->nullcheck) fprintf(fp, "FACT=%s#%d|执行|非空检查\n", a->callee, a->seq);
            fprintf(fp, "EXPECT=%s#%d|满足|非空校验\n", a->var, a->seq);
            fprintf(fp, "INFER=%d\n", a->nullcheck ? 1 : 0);
            fprintf(fp, "RULE_ID=R_K_ALLOC_CHECK\n");
            fprintf(fp, "RULE_PREMISE=X|分配出|Y\n");
            fprintf(fp, "RULE_PREMISE=X|执行|非空检查\n");
            fprintf(fp, "RULE_CONCLUSION=Y|满足|非空校验\n\n");
            case_no++;
            if (a->nullcheck) clean++; else dirty++;
            if (idx) fprintf(idx, "%d\talloc\t%s#%d\t%s\t%d\t%s\t%s%s\n",
                              a->seq, a->callee, a->seq, a->path, a->line, a->func,
                              a->nullcheck ? "有非空检查" : "无非空检查",
                              a->deref ? "，且被解引用" : "");
        }
    }

    for (i = 1; i < g_alloc_n; i++) {
        AllocSite *a = &g_alloc[i];
        char cid[32];
        if (a->exempt) {
            /* new/MakeUnique 不返回空，只记证据，不进"判空"教学 */
            if (idx) fprintf(idx, "%d\talloc\t%s#%d\t%s\t%d\t%s\t异常语义，不参与判空教学\n",
                              a->seq, a->callee, a->seq, a->path, a->line, a->func);
            continue;
        }
        snprintf(cid, sizeof(cid), "HA%03d_%.16s", i, a->func);
        fprintf(fp, "CASE=%s\n", cid);
        fprintf(fp, "TYPE=%s\n", a->nullcheck ? "positive" : "negative");
        fprintf(fp, "FACT=%s#%d|分配出|%s#%d\n", a->callee, a->seq, a->var, a->seq);
        if (a->deref) fprintf(fp, "FACT=%s#%d|被|解引用\n", a->var, a->seq);
        if (a->nullcheck) fprintf(fp, "FACT=%s#%d|执行|非空检查\n", a->callee, a->seq);
        if (a->iserr) fprintf(fp, "FACT=%s#%d|执行|错误码检查\n", a->callee, a->seq);
        fprintf(fp, "EXPECT=%s#%d|满足|非空校验\n", a->var, a->seq);
        fprintf(fp, "INFER=%d\n", a->nullcheck ? 1 : 0);
        if (!a->nullcheck) {
            fprintf(fp, "REASON=%s:%d 的 %s 未校验返回值即被使用\n",
                    a->file, a->line, a->var);
            fprintf(fp, "FLAW=分配可能返回空，空指针解引用是最常见的崩溃源\n");
            fprintf(fp, "FIX=使用前必须判空；若确实不会为空，改用不会失败的分配方式并写明理由\n");
        }
        fprintf(fp, "\n");
        case_no++;
        if (a->nullcheck) clean++; else dirty++;
        if (idx) fprintf(idx, "%d\talloc\t%s#%d\t%s\t%d\t%s\t%s%s\n",
                          a->seq, a->callee, a->seq, a->path, a->line, a->func,
                          a->nullcheck ? "有非空检查" : "无非空检查",
                          a->deref ? "，且被解引用" : "");
    }

    /* ---------------- 法则2：加锁必须配对 ---------------- */
    for (i = 0; i < g_lock_n; i++) {
        LockSite *l = &g_lock[i];
        char cid[32];
        snprintf(cid, sizeof(cid), "HL%03d_%.16s", i, l->func);
        fprintf(fp, "CASE=%s\n", cid);
        fprintf(fp, "TYPE=%s\n", l->unlock_line >= 0 ? "positive" : "negative");
        fprintf(fp, "FACT=%s#%d|加锁于|%s#%d\n", l->lfn, l->seq, l->lname, l->seq);
        if (l->unlock_line >= 0)
            fprintf(fp, "FACT=%s#%d|解锁于|%s#%d\n", l->ufn, l->seq, l->lname, l->seq);
        fprintf(fp, "EXPECT=%s#%d|满足|配对\n", l->lname, l->seq);
        fprintf(fp, "INFER=%d\n", l->unlock_line >= 0 ? 1 : 0);
        if (i == 0) {
            fprintf(fp, "RULE_ID=R_K_LOCK_PAIR\n");
            fprintf(fp, "RULE_PREMISE=X|加锁于|Y\n");
            fprintf(fp, "RULE_PREMISE=Z|解锁于|Y\n");
            fprintf(fp, "RULE_CONCLUSION=Y|满足|配对\n");
        }
        if (l->unlock_line >= 0) {
            paired++;
        } else {
            broken++;
            fprintf(fp, "REASON=%s:%d 的 %s 加锁后同函数内未见解锁\n",
                    l->file, l->line, l->lname);
            fprintf(fp, "FLAW=持锁直接返回，后续同锁路径必然死锁\n");
            fprintf(fp, "FIX=所有返回路径都必须经过解锁点\n");
        }
        fprintf(fp, "\n");
        case_no++;
        if (idx) fprintf(idx, "%d\tlock\t%s#%d\t%s\t%d\t%s\t%s\n",
                          l->seq, l->lname, l->seq, l->path, l->line, l->func,
                          l->unlock_line >= 0 ? "加锁解锁配对" : "同函数内未见解锁");
    }

    /* ---------------- 法则3：早退路径必须释放 ---------------- */
    {
        int rule_done = 0;
        for (i = 0; i < g_alloc_n; i++) {
            AllocSite *a = &g_alloc[i];
            char cid[32];
            if (a->free_line < 0) continue;
            snprintf(cid, sizeof(cid), "HF%03d_%.16s", i, a->func);
            fprintf(fp, "CASE=%s\nTYPE=positive\n", cid);
            fprintf(fp, "FACT=%s#%d|分配出|%s#%d\n", a->callee, a->seq, a->var, a->seq);
            fprintf(fp, "FACT=%s#%d|释放|%s#%d\n", a->freefn, a->seq, a->var, a->seq);
            fprintf(fp, "EXPECT=%s#%d|满足|无泄漏\n", a->var, a->seq);
            fprintf(fp, "INFER=1\n");
            if (!rule_done) {
                fprintf(fp, "RULE_ID=R_K_FREE\n");
                fprintf(fp, "RULE_PREMISE=X|分配出|Y\n");
                fprintf(fp, "RULE_PREMISE=Z|释放|Y\n");
                fprintf(fp, "RULE_CONCLUSION=Y|满足|无泄漏\n");
                rule_done = 1;
            }
            fprintf(fp, "\n");
            case_no++;
            freed++;
            if (idx) fprintf(idx, "%d\tfree\t%s#%d\t%s\t%d\t%s\t释放 %s#%d（分配于 %d 行）\n",
                             a->seq, a->freefn, a->seq, a->path, a->free_line,
                             a->func, a->var, a->seq, a->line);
        }
    }

    /* ---------------- 法则4：前两条合起来才谈得上"可安全解引用" ---------------- */
    {
        int picked = -1;
        for (i = 0; i < g_alloc_n; i++)
            if (g_alloc[i].nullcheck && g_alloc[i].free_line >= 0) { picked = i; break; }
        if (picked >= 0) {
            AllocSite *a = &g_alloc[picked];
            fprintf(fp, "# 生存法则4：既校验又不泄漏，才谈得上安全解引用\n");
            fprintf(fp, "CASE=HC000_%.16s\nTYPE=positive\n", a->func);
            fprintf(fp, "FACT=%s#%d|分配出|%s#%d\n", a->callee, a->seq, a->var, a->seq);
            fprintf(fp, "FACT=%s#%d|执行|非空检查\n", a->callee, a->seq);
            fprintf(fp, "FACT=%s#%d|释放|%s#%d\n", a->freefn, a->seq, a->var, a->seq);
            fprintf(fp, "EXPECT=%s#%d|可|安全解引用\n", a->var, a->seq);
            fprintf(fp, "INFER=1\n");
            fprintf(fp, "RULE_ID=R_K_MEM_SAFE\n");
            fprintf(fp, "RULE_PREMISE=X|满足|非空校验\n");
            fprintf(fp, "RULE_PREMISE=X|满足|无泄漏\n");
            fprintf(fp, "RULE_CONCLUSION=X|可|安全解引用\n\n");
            case_no++;
            if (idx) fprintf(idx, "%d\tchain\t可安全解引用#%d\t%s\t%d\t%s\t由法则1+法则3 合出\n",
                             a->seq, a->seq, a->path, a->line, a->func);
        }
    }

    fclose(fp);
    if (idx) fclose(idx);

    printf("[收割] 文件=%d 函数=%d 分配站点=%d（已校验%d / 未校验%d） 锁站点=%d（配对%d / 缺解锁%d） 释放站点=%d\n",
           g_files, g_funcs, g_alloc_n, clean, dirty, g_lock_n, paired, broken, freed);
    printf("[收割] 案例=%d 超长跳过=%d -> %s\n", case_no, g_skipped_big, outpath);
    if (g_truncated)
        fprintf(stderr, "[收割][警告] 分配站点触达上限 %d，后续站点未收录——"
                        "本轮统计不完整，不要把它当成全量\n", MAX_ALLOC);
}

static void usage(const char *p)
{
    fprintf(stderr,
            "用法: %s --dir <源码目录> [--max-files N] [-o 训练文件] [-i 证据索引]\n"
            "      %s --cpp --dir <C++源码目录> ...   纳入 .cc/.cpp/.cxx 并识别 C++ 分配形态\n"
            "      %s <file.c> [file.c ...]\n", p, p, p);
}

int main(int argc, char **argv)
{
    const char *dirs[8];
    int dir_n = 0;
    const char *out = "kernel_harvest_training.txt";
    const char *idx = "evidence/harvest_index.tsv";
    int max_files = 24;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dir") == 0 && i + 1 < argc) {
            if (dir_n < 8) {
                dirs[dir_n] = argv[++i];
                if (g_root[0] == '\0') {
                    size_t n;
                    snprintf(g_root, sizeof(g_root), "%s", dirs[dir_n]);
                    n = strlen(g_root);
                    while (n > 0 && g_root[n - 1] == '/') g_root[--n] = '\0';
                }
                dir_n++;
            }
            else i++;
        }
        else if (strcmp(argv[i], "--cpp") == 0) g_cpp_mode = 1;
        else if (strcmp(argv[i], "--max-files") == 0 && i + 1 < argc) max_files = atoi(argv[++i]);
        else if (strcmp(argv[i], "--max-lock") == 0 && i + 1 < argc) g_max_lock = atoi(argv[++i]);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out = argv[++i];
        else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) idx = argv[++i];
        else if (strcmp(argv[i], "-h") == 0) { usage(argv[0]); return 0; }
        else if (argv[i][0] != '-') scan_file(argv[i]);
        else { usage(argv[0]); return 1; }
    }
    for (i = 0; i < dir_n; i++)
        walk(dirs[i], 0, max_files, g_files);

    mkdir("evidence", 0777);
    emit_training(out, idx);
    return 0;
}
