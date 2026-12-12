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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ==================== 文言文可逆压缩（语义级无损协议） ====================
 * 协议格式（关键：有定界与转义，故严格可逆，不是简单的字符串替换）：
 *   1. 字典每行 "四字成语|原始因果串"。
 *   2. 压缩时把命中的原始串替换为 SLOT_OPEN + 成语字面 + SLOT_CLOSE。
 *      —— 槽里有成语字面，人眼可读；定界符让解压能精确定位。
 *   3. 原文里若本来就出现 SLOT_OPEN 字面，压缩时先转义成两个连续 SLOT_OPEN；
 *      解压时把连续两个还原成一个，避免把原文误当槽。
 *   4. 解压只认成对的 SLOT_OPEN...SLOT_CLOSE，正常裸文本一个字都不动。
 *      —— 这是无损的关键：旧的 strstr 双向替换会把原文里恰好出现的成语
 *         字面（如"二次核验"）也还原，造成不可逆的误改。
 *   5. 字典按原始串长度降序匹配，避免短串先命中破坏长串。
 *   6. 动态算力分配：简单逻辑不查字典、原样落盘；复杂因果才查字典。
 */
#define SLOT_OPEN  "\xE3\x80\x8C"   /* 「  */
#define SLOT_CLOSE "\xE3\x80\x8D"   /* 」  */
#define SLOT_OLEN  3
#define SLOT_CLEN  3
#define DICT_CAP   128
#define DICT_ORIG_CAP 512

typedef struct {
    char idiom[AIC_TEXT_CAP];
    char orig[DICT_ORIG_CAP];
    size_t olen;
} DictEntry;

/* 读字典并按原始串长度降序排列；忽略非法行。返回条数。 */
static int dict_load(DictEntry *d, int cap)
{
    FILE *fp = fopen("dict.txt", "r");
    char line[1024];
    int n = 0, i, j;
    if (!fp) return 0;
    while (fgets(line, sizeof(line), fp) && n < cap) {
        char *sep = strchr(line, '|');
        char *word, *orig;
        size_t ilen, olen;
        if (!sep) continue;
        *sep = '\0';
        word = line;
        orig = sep + 1;
        orig[strcspn(orig, "\r\n")] = '\0';
        word[strcspn(word, "\r\n")] = '\0';
        ilen = strlen(word);
        olen = strlen(orig);
        /* 协议不变量：成语与原始串都不能含槽定界符，否则无法区分转义与槽 */
        if (ilen == 0 || olen == 0 || ilen >= AIC_TEXT_CAP || olen >= DICT_ORIG_CAP) continue;
        if (strstr(word, SLOT_OPEN) || strstr(word, SLOT_CLOSE) ||
            strstr(orig, SLOT_OPEN) || strstr(orig, SLOT_CLOSE)) continue;
        snprintf(d[n].idiom, sizeof(d[n].idiom), "%s", word);
        snprintf(d[n].orig, sizeof(d[n].orig), "%s", orig);
        d[n].olen = olen;
        n++;
    }
    fclose(fp);
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (d[j].olen > d[i].olen) {
                DictEntry tmp = d[i]; d[i] = d[j]; d[j] = tmp;
            }
    return n;
}

/* 动态算力分配判据：简单逻辑（A==B 之类）原样，复杂因果才查字典 */
static int is_complex_logic(const char *s)
{
    static const char *keys[] = {
        "因为", "所以", "因此", "故", "导致", "前提", "结论", "在缺少",
        "仅凭", "必须引入", "当成", "错误", "修正", "冲突", "终判",
        "必须", "方可", "不能", "不可", "若", "则", "先", "后"
    };
    size_t i;
    if (strlen(s) > 48) return 1;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (strstr(s, keys[i])) return 1;
    return 0;
}

/* 把原文里的 SLOT_OPEN 字面转义成两个连续 SLOT_OPEN */
static void escape_open(const char *in, char *out, size_t cap)
{
    const char *p = in;
    size_t used = 0;
    while (*p) {
        const char *q = strstr(p, SLOT_OPEN);
        size_t seg;
        if (!q) {
            seg = strlen(p);
            if (used + seg >= cap) seg = cap - used - 1;
            memcpy(out + used, p, seg); out[used += seg] = '\0';
            return;
        }
        seg = (size_t)(q - p);
        if (used + seg + 2 * SLOT_OLEN >= cap) break;
        memcpy(out + used, p, seg); used += seg;
        memcpy(out + used, SLOT_OPEN, SLOT_OLEN); used += SLOT_OLEN;
        memcpy(out + used, SLOT_OPEN, SLOT_OLEN); used += SLOT_OLEN;
        p = q + SLOT_OLEN;
    }
    out[used] = '\0';
}

/* 简单逻辑原样；复杂因果查 dict.txt，用「成语」槽替换原始逻辑 */
int memory_compress_log(const char *input, char *output, size_t cap, int *changed)
{
    DictEntry dict[DICT_CAP];
    char work[8192];
    int n, i, did = 0;
    if (!input || !output || cap == 0) return -1;
    if (changed) *changed = 0;

    /* 无论简单复杂，先转义开符，保证解压严格对称 */
    escape_open(input, work, sizeof(work));

    if (is_complex_logic(input)) {
        n = dict_load(dict, DICT_CAP);
        for (i = 0; i < n; i++) {
            char repl[AIC_TEXT_CAP + SLOT_OLEN + SLOT_CLEN + 4];
            size_t rlen = 0, olen = dict[i].olen;
            char *pos;
            memcpy(repl + rlen, SLOT_OPEN, SLOT_OLEN); rlen += SLOT_OLEN;
            memcpy(repl + rlen, dict[i].idiom, strlen(dict[i].idiom));
            rlen += strlen(dict[i].idiom);
            memcpy(repl + rlen, SLOT_CLOSE, SLOT_CLEN); rlen += SLOT_CLEN;
            repl[rlen] = '\0';

            /* 替换该原始串的所有出现（旧实现只替换一次，非无损） */
            while ((pos = strstr(work, dict[i].orig)) != NULL) {
                size_t total = strlen(work);
                size_t tail = strlen(pos + olen);
                if (total - olen + rlen >= sizeof(work)) break;
                memmove(pos + rlen, pos + olen, tail + 1);
                memcpy(pos, repl, rlen);
                did = 1;
            }
        }
    }
    snprintf(output, cap, "%s", work);
    if (changed) *changed = did;
    return 0;
}

/* 按需解压：只把「成语」槽还原，裸文本（含原文同名字面）一字不动 */
int memory_decompress_log(const char *input, char *output, size_t cap)
{
    DictEntry dict[DICT_CAP];
    char work[8192];
    int n = dict_load(dict, DICT_CAP);
    const char *p = input;
    size_t used = 0;
    if (!input || !output || cap == 0) return -1;

    while (*p) {
        const char *op = strstr(p, SLOT_OPEN);
        size_t seg;
        if (!op) {
            seg = strlen(p);
            if (used + seg >= cap) seg = cap - used - 1;
            memcpy(work + used, p, seg); used += seg;
            break;
        }
        seg = (size_t)(op - p);
        if (used + seg >= cap) break;
        memcpy(work + used, p, seg); used += seg;

        /* 两个连续开符 = 原文里的字面开符 */
        if (strncmp(op + SLOT_OLEN, SLOT_OPEN, SLOT_OLEN) == 0) {
            if (used + SLOT_OLEN >= cap) break;
            memcpy(work + used, SLOT_OPEN, SLOT_OLEN); used += SLOT_OLEN;
            p = op + 2 * SLOT_OLEN;
            continue;
        }
        /* 成对槽：查字典还原；查不到就原样保留整槽，绝不丢信息 */
        {
            const char *cl = strstr(op + SLOT_OLEN, SLOT_CLOSE);
            if (!cl) {
                if (used + SLOT_OLEN >= cap) break;
                memcpy(work + used, SLOT_OPEN, SLOT_OLEN); used += SLOT_OLEN;
                p = op + SLOT_OLEN;
                continue;
            } else {
                size_t ilen = (size_t)(cl - (op + SLOT_OLEN));
                int k, found = -1;
                for (k = 0; k < n; k++) {
                    if (strlen(dict[k].idiom) == ilen &&
                        memcmp(dict[k].idiom, op + SLOT_OLEN, ilen) == 0) {
                        found = k; break;
                    }
                }
                if (found >= 0) {
                    size_t olen = dict[found].olen;
                    if (used + olen >= cap) break;
                    memcpy(work + used, dict[found].orig, olen); used += olen;
                } else {
                    size_t whole = (size_t)(cl - op) + SLOT_CLEN;
                    if (used + whole >= cap) break;
                    memcpy(work + used, op, whole); used += whole;
                }
                p = cl + SLOT_CLEN;
            }
        }
    }
    work[used] = '\0';
    snprintf(output, cap, "%s", work);
    return 0;
}

/* 无损自检：压缩再解压，逐字节比对。返回 0 无损，-1 有损。 */
int memory_roundtrip_check(const char *input, char *stage, size_t scap,
                           char *back, size_t bcap)
{
    int changed = 0;
    if (!input || !stage || !back) return -1;
    if (memory_compress_log(input, stage, scap, &changed) != 0) return -1;
    if (memory_decompress_log(stage, back, bcap) != 0) return -1;
    return strcmp(input, back) == 0 ? 0 : -1;
}

/* ==================== 两层物理归档：.tar 归档库 + .xz 压缩库 ====================
 * 第1层 tar -cf：把分片日志收进一个 .tar 归档库（只归档不压缩，可逐条列出）。
 * 第2层 xz -k  ：把 .tar 压成 .tar.xz 压缩库（-k 保留 .tar，两层同时可见）。
 * 默认不删原始分片（安全）；仅 archive clean 在归档成功后清理旧分片。
 */
static long file_size(const char *path)
{
    FILE *fp = fopen(path, "rb");
    long n = -1;
    if (!fp) return -1;
    if (fseek(fp, 0, SEEK_END) == 0) n = ftell(fp);
    fclose(fp);
    return n;
}

int memory_pack_logs(int clean_after)
{
    int rc1, rc2;
    long raw = 0, tar_sz, xz_sz;
    mkdir("data", 0755);

    /* 第1层：归档库 */
    rc1 = system("cd data && tar -cf session_archive.tar "
                 "session_*.log errors.log 2>/dev/null");
    if (rc1 != 0) {
        printf("[归档] data/session_archive.tar 生成失败（检查 data/ 是否有日志）\n");
        return -1;
    }
    printf("[第1层 归档库] data/session_archive.tar 生成完毕\n");

    /* 第2层：压缩库（-k 保留 .tar，两层并存） */
    rc2 = system("cd data && xz -k -f session_archive.tar 2>/dev/null");
    if (rc2 != 0) {
        printf("[压缩] data/session_archive.tar.xz 生成失败\n");
        return -1;
    }
    printf("[第2层 压缩库] data/session_archive.tar.xz 生成完毕\n");

    tar_sz = file_size("data/session_archive.tar");
    xz_sz  = file_size("data/session_archive.tar.xz");
    printf("[体积] 归档库 %ld B → 压缩库 %ld B（xz 压缩率 %.1f%%）\n",
           tar_sz, xz_sz,
           tar_sz > 0 ? 100.0 * (1.0 - (double)xz_sz / (double)tar_sz) : 0.0);

    if (clean_after) {
        /* 归档+压缩均成功后才清理，且保留 errors.log 便于随时追加 */
        system("cd data && rm -f session_*.log 2>/dev/null");
        printf("[清理] 旧分片 session_*.log 已移除（错误日志 errors.log 保留）\n");
        (void)raw;
    }
    return 0;
}

/* ==================== 分片温记忆日志 ==================== */
static unsigned g_shard = 0;
static size_t   g_shard_size = 0;
static char     g_shard_path[256];

int memory_open_logs(Brain *b)
{
    if (!b) return -1;
    mkdir("data", 0755);
    g_shard = 0;
    g_shard_size = 0;
    snprintf(g_shard_path, sizeof(g_shard_path), "data/session_%06u.log", g_shard);
    b->compressed_logs = 0;
    return 0;
}

int memory_log_step(Brain *b, const char *raw, char *compressed, size_t cap)
{
    FILE *fp;
    char line[1024];
    int changed = 0;
    size_t len;
    if (!b || !raw || !compressed || cap == 0) return -1;
    if (memory_compress_log(raw, compressed, cap, &changed) != 0) return -1;
    if (changed) b->compressed_logs++;

    len = strlen(compressed) + 8;
    if (g_shard_size + len > AIC_LOG_SHARD_CAP) {
        g_shard++;
        g_shard_size = 0;
        snprintf(g_shard_path, sizeof(g_shard_path), "data/session_%06u.log", g_shard);
    }
    fp = fopen(g_shard_path, "a");
    if (!fp) return -1;
    snprintf(line, sizeof(line), "[STEP] %s\n", compressed);
    fputs(line, fp);
    fclose(fp);
    g_shard_size += strlen(line);
    return 0;
}

/* 错误经验四字段落盘（温记忆，不触发 Git） */
int memory_record_error(Brain *b, const char *case_id,
                        const char *wrong_reason, const char *logical_flaw,
                        const char *fix_plan, const char *correct_chain)
{
    ErrorTrace *e;
    FILE *fp;
    if (!b || b->error_count >= AIC_ERROR_CAP) return -1;
    e = &b->errors[b->error_count++];
    snprintf(e->case_id, sizeof(e->case_id), "%s", case_id);
    snprintf(e->wrong_reason, sizeof(e->wrong_reason), "%s", wrong_reason);
    snprintf(e->logical_flaw, sizeof(e->logical_flaw), "%s", logical_flaw);
    snprintf(e->fix_plan, sizeof(e->fix_plan), "%s", fix_plan);
    snprintf(e->correct_chain, sizeof(e->correct_chain), "%s", correct_chain);

    mkdir("data", 0755);
    fp = fopen("data/errors.log", "a");
    if (fp) {
        fprintf(fp,
                "CASE=%s\n原因=%s\n漏洞=%s\n修正=%s\n正确链路=%s\n---\n",
                e->case_id, e->wrong_reason, e->logical_flaw,
                e->fix_plan, e->correct_chain);
        fclose(fp);
    }
    return 0;
}
