#include "aic.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 生成规则文件时写进文件头的许可声明，与源码文件头保持一致 */
static const char rule_license[] =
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

/* shell 单引号转义：把任意字符串安全地包成一个 shell 参数 */
static void shell_quote(const char *src, char *dst, size_t cap)
{
    size_t j = 0;
    if (!dst || cap == 0) return;
    if (cap < 4) { dst[0] = '\0'; return; }
    dst[j++] = '\'';
    while (*src && j + 5 < cap) {
        if (*src == '\'') {
            dst[j++] = '\''; dst[j++] = '\\'; dst[j++] = '\''; dst[j++] = '\'';
        } else {
            dst[j++] = *src;
        }
        src++;
    }
    dst[j++] = '\'';
    dst[j] = '\0';
}

/*
 * 模块4：Git 静默交互
 * 只有重大规则/错误修正写入 cold_repo/rules/ 后才提交；
 * 高频温记忆日志只写 data/，绝不触发 commit。
 */

/* 规则用到的谓词签名也要跟着落盘。
 * 否则重开一次进程，只在训练文件里声明过的签名就丢了——签名一丢，
 * 静态判死的规则会复活、类型门禁形同虚设。签名是知识，不是运行期装饰。 */
static void emit_signatures(FILE *fp, const Brain *b, const Rule *r)
{
    int seen[AIC_PREMISE_CAP + 1], nseen = 0, i, k;
    for (i = 0; i <= r->premise_count; i++) {
        int pred = (i < r->premise_count) ? r->premises[i][1] : r->conclusion[1];
        int a1, a2, dup = 0;
        if (pred <= 0) continue;
        for (k = 0; k < nseen; k++) if (seen[k] == pred) { dup = 1; break; }
        if (dup || nseen > AIC_PREMISE_CAP) continue;
        seen[nseen++] = pred;
        engine_pred_sig(b, pred, &a1, &a2);
        if (a1 == TYPE_ANY && a2 == TYPE_ANY) continue;
        fprintf(fp, "# sig:%s|%s|%s\n", engine_sym_text(b, pred),
                engine_type_name(a1), engine_type_name(a2));
    }
}

/* 压测开关：AIC_NO_GIT=1 时只推理不落盘。
 * 冷记忆的代价是一次 fork+exec 一次 commit，几千条规则时它会把
 * "推理耗时"彻底淹没——压测要量的是引擎，不是磁盘。 */
static int git_enabled(void)
{
    static int cached = -1;
    if (cached < 0) cached = getenv("AIC_NO_GIT") ? 0 : 1;
    return cached;
}

/* 冷记忆库兜底自检。
 * 正常路径由 main.c 的门禁从 cold_repo.tar.xz 还原整库（含 .git 历史）；
 * 但源码目录直接跑、或用户手动删过 .git 时，这里再兜一层——不先建好，
 * 下面每条 git 命令都会静默失败，看起来像"冷记忆坏了"。
 * 顺手补一个仓库局部身份：没配过 git 的人提交会直接失败。 */
static void git_store_ensure(const char *repo)
{
    char qrepo[512], cmd[2048];
    shell_quote(repo, qrepo, sizeof(qrepo));
    snprintf(cmd, sizeof(cmd),
             "cd %s && { [ -d .git ] || git init -q; } "
             "&& { git config user.email >/dev/null 2>&1 "
             "|| git config user.email causalnode@localhost; } "
             "&& { git config user.name >/dev/null 2>&1 "
             "|| git config user.name CausalNode; }",
             qrepo);
    if (system(cmd) != 0) return;
}

int git_store_commit_rule(const Brain *b, const char *repo,
                          const char *rule_id, const char *body)
{
    char path[512], relpath[256];
    char qrepo[512], qpath[768], qmsg[256];
    char cmd[4096];
    char gen[3072];
    FILE *fp;
    const char *origin = "unknown";
    const Rule *self = NULL;
    int i;
    (void)b;

    if (!git_enabled()) return 0;

    for (i = 0; b && i < b->rule_count; i++)
        if (strcmp(b->rules[i].rule_id, rule_id) == 0) {
            origin = b->rules[i].origin;
            self = &b->rules[i];
            break;
        }

    /* body 为空不等于"没话可说"——规则本体就是内容。
     * 早先正向案例没有 FIX= 字段，落盘就成了"正向固化："加一片空白，
     * 冷记忆里躺着一条谁也读不懂的规则。现在改由 nlg 现场生成：
     * 一段文言铭文 + 一句可逐字追溯到规则三元组的白文。 */
    if ((!body || !body[0]) && self) {
        char cl[1024] = "", wt[1024] = "";
        nlg_rule_classic(b, self, cl, sizeof(cl));
        nlg_rule_text(b, self, wt, sizeof(wt));
        snprintf(gen, sizeof(gen), "正向固化：\n铭曰：%s\n白文：%s", cl, wt);
        body = gen;
    }

    snprintf(path, sizeof(path), "%s/rules/%s.rule", repo, rule_id);
    snprintf(relpath, sizeof(relpath), "rules/%s.rule", rule_id);
    fp = fopen(path, "w");
    if (!fp) return -1;
    fprintf(fp, "%s", rule_license);
    fprintf(fp, "# rule_id: %s\n# origin: %s\n", rule_id, origin);

    /* 结构化字段：让规则可被机器回载（冷记忆 -> 热记忆） */
    for (i = 0; b && i < b->rule_count; i++)
        if (strcmp(b->rules[i].rule_id, rule_id) == 0) {
            const Rule *r = &b->rules[i];
            int p, k, slot;
            fprintf(fp, "# active: %d\n# verified: %d\n# refuted: %d\n# support: %d\n",
                    r->active, r->verified_count, r->refute_count, r->support_count);
            /* 变量类型约束也要持久化：冷记忆回载后类型检查照样生效 */
            fprintf(fp, "# vartype:");
            for (slot = 0; slot < AIC_BIND_CAP; slot++)
                fprintf(fp, "%s%s", slot ? "|" : "",
                        engine_type_name(r->var_type[slot]));
            fprintf(fp, "\n");
            for (p = 0; p < r->premise_count; p++) {
                /* 否定前提写成 "# premise:!X|p|Y" */
                fprintf(fp, "# premise:%s", (r->premise_polarity[p] == -1) ? "!" : "");
                for (k = 0; k < 3; k++) {
                    int v = r->premises[p][k];
                    if (v == AIC_VAR_X) fprintf(fp, "%sX", k ? "|" : "");
                    else if (v == AIC_VAR_Y) fprintf(fp, "%sY", k ? "|" : "");
                    else if (v == AIC_VAR_Z) fprintf(fp, "%sZ", k ? "|" : "");
                    else if (v == AIC_VAR_W) fprintf(fp, "%sW", k ? "|" : "");
                    else if (v == AIC_WILDCARD) fprintf(fp, "%s*", k ? "|" : "");
                    else fprintf(fp, "%s%s", k ? "|" : "", engine_sym_text(b, v));
                }
                fprintf(fp, "\n");
            }
            fprintf(fp, "# conclusion:");
            for (k = 0; k < 3; k++) {
                int v = r->conclusion[k];
                if (v == AIC_VAR_X) fprintf(fp, "%sX", k ? "|" : "");
                else if (v == AIC_VAR_Y) fprintf(fp, "%sY", k ? "|" : "");
                else if (v == AIC_VAR_Z) fprintf(fp, "%sZ", k ? "|" : "");
                else if (v == AIC_VAR_W) fprintf(fp, "%sW", k ? "|" : "");
                else if (v == AIC_WILDCARD) fprintf(fp, "%s*", k ? "|" : "");
                else fprintf(fp, "%s%s", k ? "|" : "", engine_sym_text(b, v));
            }
            fprintf(fp, "\n# polarity: %+d\n", r->conclusion_polarity);
            emit_signatures(fp, b, r);
            break;
        }
    fprintf(fp, "\n%s\n", body ? body : "");
    fclose(fp);

    shell_quote(repo, qrepo, sizeof(qrepo));
    shell_quote(relpath, qpath, sizeof(qpath));
    shell_quote(rule_id, qmsg, sizeof(qmsg));
    git_store_ensure(repo);
    snprintf(cmd, sizeof(cmd),
             "cd %s && git add %s && git commit -m %s 2>/dev/null",
             qrepo, qpath, qmsg);
    printf("[Git] %s\n", cmd);
    return system(cmd);
}

int git_store_tag_error(const char *repo, const char *error_id)
{
    char qrepo[512], qtag[256], qmsg[256], cmd[4096];
    char tag[128];
    snprintf(tag, sizeof(tag), "error_%s", error_id);
    shell_quote(repo, qrepo, sizeof(qrepo));
    shell_quote(tag, qtag, sizeof(qtag));
    shell_quote(error_id, qmsg, sizeof(qmsg));
    git_store_ensure(repo);
    snprintf(cmd, sizeof(cmd),
             "cd %s && git tag -a %s -m %s 2>/dev/null",
             qrepo, qtag, qmsg);
    printf("[Git] %s\n", cmd);
    return system(cmd);
}

int git_store_cleanup_branches(const char *repo)
{
    char qrepo[512], cmd[1024];
    shell_quote(repo, qrepo, sizeof(qrepo));
    /* 删除已经合并到 main 的废弃分支，保留 main 与当前分支 */
    snprintf(cmd, sizeof(cmd),
             "cd %s && git branch --merged main | grep -v '^\\*' | grep -v ' main$' "
             "| xargs -r git branch -d 2>/dev/null",
             qrepo);
    printf("[Git] %s\n", cmd);
    return system(cmd);
}

/* 把 "X|基于微架构|Zen5" 解析为规则三元组；X/Y 为变量，* 为通配 */
static int parse_rule_slot(Brain *b, const char *text, const char *origin)
{
    char buf[AIC_TEXT_CAP * 2];
    if (!text) return AIC_WILDCARD;
    if (strcmp(text, "X") == 0) return AIC_VAR_X;
    if (strcmp(text, "Y") == 0) return AIC_VAR_Y;
    if (strcmp(text, "Z") == 0) return AIC_VAR_Z;
    if (strcmp(text, "W") == 0) return AIC_VAR_W;
    if (strcmp(text, "*") == 0 || text[0] == '\0') return AIC_WILDCARD;
    snprintf(buf, sizeof(buf), "%s", text);
    return engine_sym_intern(b, buf, 1, origin);
}

static int parse_rule_triple(Brain *b, const char *text, int out[3], const char *origin)
{
    char buf[512];
    char *tok[3];
    int i, n = 0;
    snprintf(buf, sizeof(buf), "%s", text ? text : "");
    tok[n++] = buf;
    for (i = 0; buf[i]; i++)
        if (buf[i] == '|') { buf[i] = '\0'; if (n < 3) tok[n++] = buf + i + 1; }
    if (n != 3) return -1;
    for (i = 0; i < 3; i++) out[i] = parse_rule_slot(b, tok[i], origin);
    return 0;
}

static void trim_inplace(char *s)
{
    char *p = s;
    size_t n;
    while (*p == ' ') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n > 0 && s[n - 1] == ' ') s[--n] = '\0';
}

/* 回载单个 .rule 文件：成功重建 1 条规则返回 1，无结构化字段返回 0，失败 -1 */
static int load_one_rule(Brain *b, const char *path)
{
    FILE *fp;
    char line[512], vals[512];
    Rule r;
    int have_prem = 0, have_con = 0, nprem = 0, pol = 1, i;
    char rid[32] = "", origin[192] = "cold: reload";

    fp = fopen(path, "r");
    if (!fp) return -1;
    memset(&r, 0, sizeof(r));
    r.conclusion_polarity = 1;
    for (i = 0; i < AIC_PREMISE_CAP; i++) r.premise_polarity[i] = 1;

    while (fgets(line, sizeof(line), fp)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        if (strncmp(line, "# rule_id:", 10) == 0) {
            snprintf(rid, sizeof(rid), "%.31s", line + 10);
            trim_inplace(rid);
        } else if (strncmp(line, "# origin:", 9) == 0) {
            /* 前缀折叠：不管文件里叠了几层 "cold: "，回载后只留一层。
             * 早先无条件加前缀，回载一次多一层，跑得越久 origin 越长
             * （cold: cold: ... learned:xxx），既读不懂又天天制造假 diff。
             * 折叠完为空说明来源本来就没记，给个明确的值，别再产出一个光秃秃的 "cold:"。 */
            const char *o = line + 9;
            while (*o == ' ') o++;
            while (strncmp(o, "cold:", 5) == 0) {
                o += 5;
                while (*o == ' ') o++;
            }
            if (*o == '\0')
                snprintf(origin, sizeof(origin), "cold: reload");
            else
                snprintf(origin, sizeof(origin), "cold: %.180s", o);
            trim_inplace(origin);
        } else if (strncmp(line, "# active:", 9) == 0) {
            r.active = atoi(line + 9);
        } else if (strncmp(line, "# verified:", 11) == 0) {
            r.verified_count = atoi(line + 11);
        } else if (strncmp(line, "# refuted:", 10) == 0) {
            r.refute_count = atoi(line + 10);
        } else if (strncmp(line, "# support:", 10) == 0) {
            r.support_count = atoi(line + 10);
        } else if (strncmp(line, "# vartype:", 10) == 0) {
            /* "# vartype:文件|文件|任意|任意" —— 按 X/Y/Z/W 槽位顺序 */
            char *tok, *save = NULL;
            int slot = 0;
            snprintf(vals, sizeof(vals), "%s", line + 10);
            trim_inplace(vals);
            for (tok = strtok_r(vals, "|", &save); tok && slot < AIC_BIND_CAP;
                 tok = strtok_r(NULL, "|", &save), slot++) {
                int t = engine_type_parse(tok);
                if (t >= 0) r.var_type[slot] = t;
            }
        } else if (strncmp(line, "# sig:", 6) == 0) {
            /* "# sig:挂载于|进程|主机" —— 谓词签名随规则一起回载 */
            char buf[256], *p1, *p2;
            int a1, a2, e1, e2, pred;
            snprintf(buf, sizeof(buf), "%.200s", line + 6);
            trim_inplace(buf);
            p1 = strchr(buf, '|');
            if (!p1) continue;
            *p1++ = '\0';
            p2 = strchr(p1, '|');
            if (!p2) continue;
            *p2++ = '\0';
            a1 = engine_type_parse(p1);
            a2 = engine_type_parse(p2);
            if (a1 < 0 || a2 < 0) continue;
            pred = engine_sym_intern(b, buf, 2, "cold:signature");
            if (pred <= 0) continue;
            engine_pred_sig(b, pred, &e1, &e2);
            if (e1 == TYPE_ANY && e2 == TYPE_ANY) {
                engine_pred_set_sig(b, pred, a1, a2);
            } else if (e1 != a1 || e2 != a2) {
                fprintf(stderr, "[类型] 冷记忆里的签名 %s 与现行签名冲突，保留现行（%s×%s）\n",
                        buf, engine_type_name(e1), engine_type_name(e2));
            }
        } else if (strncmp(line, "# premise:", 10) == 0) {
            int ppol = 1;
            snprintf(vals, sizeof(vals), "%s", line + 10);
            trim_inplace(vals);
            if (vals[0] == '!') {
                ppol = -1;
                memmove(vals, vals + 1, strlen(vals));
            }
            if (nprem < AIC_PREMISE_CAP &&
                parse_rule_triple(b, vals, r.premises[nprem], origin) == 0) {
                r.premise_polarity[nprem] = ppol;
                nprem++; have_prem = 1;
            }
        } else if (strncmp(line, "# conclusion:", 13) == 0) {
            snprintf(vals, sizeof(vals), "%s", line + 13);
            trim_inplace(vals);
            if (parse_rule_triple(b, vals, r.conclusion, origin) == 0) have_con = 1;
        } else if (strncmp(line, "# polarity:", 11) == 0) {
            pol = (strchr(line + 11, '-')) ? -1 : 1;
        }
    }
    fclose(fp);

    if (!rid[0] || !have_prem || !have_con) return 0;  /* 旧格式文件，跳过 */
    snprintf(r.rule_id, sizeof(r.rule_id), "%s", rid);
    r.premise_count = nprem;
    r.conclusion_polarity = pol;
    snprintf(r.origin, sizeof(r.origin), "%s", origin);

    /* 避免与已有规则重名 */
    for (i = 0; i < b->rule_count; i++)
        if (strcmp(b->rules[i].rule_id, rid) == 0) return 0;

    if (guard_rule(b, &r) == 1) r.active = 0;
    if (b->rule_count >= AIC_RULE_CAP) return -1;
    b->rules[b->rule_count++] = r;
    return 1;
}

/* 冷记忆回载：扫描 repo/rules 下所有 .rule 文件，把已固化的规则重建进工作记忆 */
int git_store_load_rules(Brain *b, const char *repo)
{
    char dir[512];
    DIR *dp;
    struct dirent *ent;
    int n = 0;

    if (!b || !repo) return -1;
    snprintf(dir, sizeof(dir), "%s/rules", repo);
    dp = opendir(dir);
    if (!dp) return 0;
    while ((ent = readdir(dp)) != NULL) {
        size_t len = strlen(ent->d_name);
        char path[640];
        if (len < 6 || strcmp(ent->d_name + len - 5, ".rule") != 0) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (load_one_rule(b, path) == 1) n++;
    }
    closedir(dp);
    printf("[冷记忆回载] 从 %s 恢复规则 %d 条\n", dir, n);
    return n;
}
