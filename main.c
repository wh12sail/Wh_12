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
#include <time.h>

static void run_cmd(const char *cmd)
{
    int rc = system(cmd);
    (void)rc;
}

/* 冷记忆库就绪门禁。
 *
 * 外层 git 不接受嵌套仓库：cold_repo/.git 若直接提交，外层只记一个 gitlink
 * （160000），别人 clone 下来是空目录，规则和提交历史全丢。所以整库以
 * cold_repo.tar.xz 作为普通文件随源码分发，首次运行时就地解压。
 *
 * 三段顺序刻意如此：目录一旦存在就绝不碰它。那里面是用户跑出来的记忆，
 * 哪怕看起来空或乱，也不能被覆盖——保护数据优先于"修复"结构。 */
static void ensure_cold_repo_ready(void)
{
    struct stat st;

    /* 1. 本地冷库已在：直接挂载，不解压、不覆盖 */
    if (stat("cold_repo", &st) == 0 && S_ISDIR(st.st_mode))
        return;

    /* 2. 没有目录、有压缩包：还原规则与 git 历史 */
    if (stat("cold_repo.tar.xz", &st) == 0) {
        printf("[CausalNode] 未找到冷记忆库，从 cold_repo.tar.xz 还原...\n");
        /* 以落地结果为准，不看 tar 的退出码：某些受限文件系统（沙箱、只读
         * mtime）里 tar 恢复时间戳会报错，文件其实已经正确解压。规则目录
         * 在就说明还原成功，不能因为一句 warning 把用户挡在门外。 */
        system("tar -xJf cold_repo.tar.xz 2>/dev/null");
        if (stat("cold_repo/rules", &st) == 0 && S_ISDIR(st.st_mode)) {
            printf("[CausalNode] 冷记忆库已就绪。\n");
            return;
        }
        fprintf(stderr, "[CausalNode] 冷记忆库解压失败：请确认系统装有 tar 与 xz，"
                        "且 cold_repo.tar.xz 完整。\n");
        exit(1);
    }

    /* 3. 两者都没有：新建空库。git 身份由 git_store_ensure() 按需补，
     *    这里只负责把目录结构立起来，保证后续回载不报错。 */
    printf("[CausalNode] 未找到冷记忆库与压缩包，初始化空库...\n");
    if (system("mkdir -p cold_repo/rules") != 0) {
        fprintf(stderr, "[CausalNode] 无法创建 cold_repo 目录。\n");
        exit(1);
    }
}

static void dump_facts(const Brain *b, const char *title)
{
    int i;
    printf("\n--- %s ---\n", title);
    for (i = 0; i < b->fact_count; i++) {
        const Fact *f = &b->facts[i];
        printf("  (%s, %s, %s) 极性=%+d 来源=%s\n",
               engine_sym_text(b, f->tri[0]),
               engine_sym_text(b, f->tri[1]),
               engine_sym_text(b, f->tri[2]),
               f->polarity, f->origin);
    }
}

static void dump_trace(const Brain *b, const char *title)
{
    int i;
    printf("\n--- %s ---\n", title);
    for (i = 0; i < b->trace_count; i++) {
        const TraceStep *t = &b->trace[i];
        printf("  step%03d [%s] (%s, %s, %s) 极性=%+d via %s\n",
               t->step, t->note,
               engine_sym_text(b, t->conclusion[0]),
               engine_sym_text(b, t->conclusion[1]),
               engine_sym_text(b, t->conclusion[2]),
               t->polarity,
               t->fired_rule < 0 ? "SELF/GUARD" : b->rules[t->fired_rule].rule_id);
    }
}

/* 公共初始化：创建 Brain、Arena、冷/温记忆 */
static Brain *seed_init(void)
{
    Brain *b = (Brain *)calloc(1, sizeof(Brain));
    if (!b) return NULL;
    if (arena_init(&b->arena, 1024u * 1024u) != 0) {
        free(b);
        return NULL;
    }
    if (!engine_legacy_mode() && engine_index_init(b) != 0) {   /* 谓词倒排 + 结论哈希 */
        arena_destroy(&b->arena);
        free(b);
        return NULL;
    }
    printf("========== 0. 冷记忆与温记忆初始化 ==========\n");
    ensure_cold_repo_ready();
    run_cmd("mkdir -p cold_repo/rules data");
    /* 解压出来的冷库已经带着完整 .git 历史，git init 在已有仓库上是幂等的；
     * 用户手里那个空库则需要这条把它初始化。身份配置同理，不覆盖已有身份。 */
    run_cmd("git -C cold_repo init -q -b main");
    run_cmd("git -C cold_repo config user.email >/dev/null 2>&1 || "
            "git -C cold_repo config user.email seed@local");
    run_cmd("git -C cold_repo config user.name >/dev/null 2>&1 || "
            "git -C cold_repo config user.name Seed");
    memory_open_logs(b);
    return b;
}

static void seed_destroy(Brain *b)
{
    if (!b) return;
    engine_index_free(b);
    arena_destroy(&b->arena);
    free(b);
}

static int run_demo(void)
{
    Brain *b = seed_init();
    int a, bb, h, e, tri[3];
    char compressed[512], restored[512];
    if (!b) return 1;

    printf("\n========== 1. 种子规则加载（含门禁冲突消解）==========\n");
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);   /* 签名就位后，把类型约束重新压到全部规则上 */
    printf("符号=%d 规则=%d 事实=%d\n", b->symbol_count, b->rule_count, b->fact_count);

    a  = engine_sym_find(b, "文件A");
    bb = engine_sym_find(b, "文件B");
    h  = engine_sym_find(b, "哈希一致");
    e  = engine_sym_find(b, "实体一致");

    printf("\n========== 2. 投喂单一证据并推理 ==========\n");
    tri[0] = a; tri[1] = h; tri[2] = bb;
    engine_fact_assert(b, tri, 1, -1, "human:input#1");
    printf("[门禁] 尝试写入空溯源事实: %s\n",
           engine_fact_assert(b, tri, 1, -1, "") == 0 ? "意外通过" : "已拒绝");
    memory_log_step(b, "文件A 哈希一致 文件B", compressed, sizeof(compressed));
    printf("[温记忆] 简单逻辑原样: %s\n", compressed);

    engine_think(b, 32);
    dump_facts(b, "推理后的工作记忆");
    dump_trace(b, "推理轨迹");

    printf("\n========== 3. 记录错误经验并查字典压缩 ==========\n");
    memory_record_error(b, "E001",
                        "把单一弱证据当成终判结论",
                        "仅凭哈希一致即判定文件同源",
                        "禁止未验证规则直接终判；必须引入实体内容二次核验后方可终判",
                        "哈希一致 -> 需二次核验 -> 实体一致 -> 同源");

    memory_log_step(b,
        "因为仅凭哈希一致即判定文件同源，所以导致在缺少实体核验的情况下强行断定来源一致",
        compressed, sizeof(compressed));
    printf("[温记忆] 原始复杂因果 -> 文言文压缩: %s\n", compressed);
    memory_decompress_log(compressed, restored, sizeof(restored));
    printf("[温记忆] 按需解压还原: %s\n", restored);

    printf("\n========== 4. 错误修正写入 cold_repo/rules 并提交 ==========\n");
    {
        Rule *fix = &b->rules[b->rule_count++];
        memset(fix, 0, sizeof(*fix));
        strcpy(fix->rule_id, "FIX_E001");
        fix->premises[0][0] = AIC_VAR_X;
        fix->premises[0][1] = h;
        fix->premises[0][2] = AIC_VAR_Y;
        fix->premise_count = 1;
        fix->conclusion[0] = AIC_VAR_X;
        fix->conclusion[1] = engine_sym_find(b, "需二次核验");
        fix->conclusion[2] = AIC_VAR_Y;
        fix->conclusion_polarity = 1;
        strcpy(fix->origin, "learned:error/E001");
        fix->verified_count = 100;
        fix->active = 1;
    }
    git_store_commit_rule(b, "cold_repo", "FIX_E001",
                          "错误修正E001：单一证据不得终判，必须二次核验");
    git_store_tag_error("cold_repo", "E001");

    printf("\n========== 5. 二次核验后再次推理 ==========\n");
    tri[0] = a; tri[1] = e; tri[2] = bb;
    engine_fact_assert(b, tri, 1, -1, "human:verify#2");
    engine_think(b, 32);
    dump_facts(b, "最终工作记忆");
    dump_trace(b, "最终推理轨迹");

    printf("\n========== 6. 重大规则固化与废弃分支清理 ==========\n");
    git_store_commit_rule(b, "cold_repo", "M1_SINGLE_EVIDENCE",
                          "元规则：单一证据不终判，必须引入实体二次核验");
    git_store_cleanup_branches("cold_repo");

    printf("\n========== 统计 ==========\n");
    printf("符号=%d 事实=%d 规则=%d 轨迹=%d 错误案例=%d 压缩日志=%d 门禁拒绝=%d Arena已用=%zuB\n",
           b->symbol_count, b->fact_count, b->rule_count, b->trace_count,
           b->error_count, b->compressed_logs, b->rejected_writes,
           b->arena.offset);

    seed_destroy(b);
    return 0;
}

/* 把 "主体|谓词|客体" 文本拆成三元组并 intern + 断言为外部事实。
 * "!" 前缀表示该事实被明确判假（已知不成立，而非不知道）。
 * 返回 0 成功，-1 格式错误，-2 论元类型不符（论据存在但站位不对）。 */
static int assert_fact_text(Brain *b, const char *spec, char *why, size_t cap)
{
    char buf[256], *p[3], *save = NULL;
    int i, tri[3], pol = 1;
    snprintf(buf, sizeof(buf), "%s", spec ? spec : "");
    if (buf[0] == '!') {
        pol = -1;
        memmove(buf, buf + 1, strlen(buf));
    }
    p[0] = strtok_r(buf, "|", &save);
    p[1] = strtok_r(NULL, "|", &save);
    p[2] = strtok_r(NULL, "|", &save);
    if (!p[0] || !p[1] || !p[2]) return -1;
    for (i = 0; i < 3; i++) {
        tri[i] = engine_sym_intern(b, p[i], 1, "human:say");
        if (tri[i] <= 0) return -1;
    }
    if (engine_type_violation(b, tri, why, cap)) return -2;
    return engine_fact_assert(b, tri, pol, -1, "human:say");
}

/* 从文本解析三元组符号（不断言），供 explain/report 使用。 */
static int parse_tri_text(Brain *b, const char *spec, int tri[3])
{
    char buf[256], *p[3], *save = NULL;
    int i;
    snprintf(buf, sizeof(buf), "%s", spec);
    p[0] = strtok_r(buf, "|", &save);
    p[1] = strtok_r(NULL, "|", &save);
    p[2] = strtok_r(NULL, "|", &save);
    if (!p[0] || !p[1] || !p[2]) return -1;
    for (i = 0; i < 3; i++) {
        tri[i] = engine_sym_intern(b, p[i], 1, "human:query");
        if (tri[i] <= 0) return -1;
    }
    return 0;
}

/* say：投喂事实 -> 推理 -> 用自然语言把种子"想到"的东西讲出来 */
static int run_say(int argc, char **argv)
{
    Brain *b = seed_init();
    char text[2048];
    int i;
    if (!b) return 1;
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);   /* 签名就位后，把类型约束重新压到全部规则上 */

    if (argc < 3) {
        fprintf(stderr, "用法: %s say <主体|谓词|客体> [更多事实...]\n", argv[0]);
        seed_destroy(b);
        return 1;
    }
    printf("\n========== 种子加载完成：符号=%d 规则=%d ==========\n",
           b->symbol_count, b->rule_count);

    for (i = 2; i < argc; i++) {
        int before = b->fact_count;
        char why[192] = "";
        int rc = assert_fact_text(b, argv[i], why, sizeof(why));
        if (rc == -2)
            printf("\n[种子] 这条事实在类型上站不住：%s。我不接受它。\n", why);
        else if (rc != 0)
            fprintf(stderr, "[say] 事实无法写入: %s\n", argv[i]);
        else if (b->fact_count > before) {
            const Fact *f = &b->facts[b->fact_count - 1];
            nlg_triple_text(b, f->tri, text, sizeof(text));
            printf("\n[种子观察到] %s%s。\n",
                   f->polarity == -1 ? "（判为假）" : "", text);
        } else {
            printf("\n[种子] 这条已经知道，或与已有记忆冲突，未改变记忆。\n");
        }
    }

    engine_think(b, 64);

    printf("\n========== 种子由此推出 ==========\n");
    {
        int printed = 0, j;
        for (j = 0; j < b->trace_count; j++) {
            const TraceStep *t = &b->trace[j];
            if (t->fired_rule < 0) continue;   /* 跳过发散/外部 */
            if (nlg_explain(b, t->conclusion, t->bind, text, sizeof(text)) == 0) {
                printf("  · %s\n", text);
                printed++;
            }
        }
        if (printed == 0)
            printf("  （由这些事实暂未触发新结论，种子保持沉默——不编造。）\n");
    }
    seed_destroy(b);
    return 0;
}

/* explain：给定一个结论，让种子从规则库反向说明"凭什么能这么说" */
static int run_explain(const char *spec)
{
    Brain *b = seed_init();
    int tri[3];
    char text[4096];
    if (!b) return 1;
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);   /* 签名就位后，把类型约束重新压到全部规则上 */
    if (parse_tri_text(b, spec, tri) != 0) {
        fprintf(stderr, "用法: aic_seed explain <主体|谓词|客体>\n");
        seed_destroy(b);
        return 1;
    }
    printf("\n========== 种子解释 ==========\n");
    /* 先看它是否已是已知事实：若是，给出溯源链；若不是，直接给规则库依据。
     * 避免"先说不知道、后又解释"的自相矛盾。 */
    {
        int known = 0, k;
        for (k = 0; k < b->fact_count; k++) {
            const Fact *f = &b->facts[k];
            if (f->tri[0] == tri[0] && f->tri[1] == tri[1] && f->tri[2] == tri[2]) {
                known = 1; break;
            }
        }
        if (known) {
            if (nlg_explain(b, tri, NULL, text, sizeof(text)) == 0)
                printf("%s\n", text);
        } else if (nlg_why(b, tri, text, sizeof(text)) == 0) {
            printf("%s\n", text);
        }
    }
    seed_destroy(b);
    return 0;
}

/* report：种子用自然语言报告自己知道什么 */
static int run_report(void)
{
    Brain *b = seed_init();
    char text[8192];
    if (!b) return 1;
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);   /* 签名就位后，把类型约束重新压到全部规则上 */
    printf("\n========== 种子自述 ==========\n");
    if (nlg_report(b, text, sizeof(text)) == 0)
        printf("%s\n", text);
    seed_destroy(b);
    return 0;
}

static int run_train(const char *path)
{
    Brain *b = seed_init();
    /* 真实源码收割会一次带来数百个案例：容量给足并放堆上，
     * 避免"只跑了前 64 例"这种静默截断。 */
    TrainCase *cases;
    int n, mismatch, rc;

    if (!b) return 1;
    cases = (TrainCase *)calloc(AIC_TRAIN_CASE_CAP, sizeof(TrainCase));
    if (!cases) { seed_destroy(b); return 1; }
    printf("\n========== 1. 种子规则加载 + 冷记忆回载 ==========\n");
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);   /* 签名就位后，把类型约束重新压到全部规则上 */
    printf("符号=%d 规则=%d 事实=%d\n", b->symbol_count, b->rule_count, b->fact_count);

    {
        clock_t t_parse = clock();
        if (path && strcmp(path, "-") == 0) {
        printf("从标准输入读取训练案例...\n");
        n = train_parse_stream(b, stdin, cases, AIC_TRAIN_CASE_CAP);
    } else {
        printf("从文件读取训练案例: %s\n", path ? path : "(未指定)");
            n = train_parse_file(b, path, cases, AIC_TRAIN_CASE_CAP);
        }
        printf("[计时] 解析+建符号表 %.2f 秒\n",
               (double)(clock() - t_parse) / CLOCKS_PER_SEC);
    }
    if (n <= 0) {
        fprintf(stderr, "没有读到有效训练案例，训练中止。\n");
        free(cases);
        seed_destroy(b);
        return 1;
    }

    {
        clock_t t_train = clock();
        mismatch = train_run(b, cases, n);
        printf("[计时] 训练(断言+推理+落日志) %.2f 秒\n",
               (double)(clock() - t_train) / CLOCKS_PER_SEC);
    }
    printf("符号=%d 事实=%d 规则=%d(生效%d) 轨迹=%d 错误案例=%d 冲突=%d 压缩日志=%d 门禁拒绝=%d\n",
           b->symbol_count, b->fact_count, b->rule_count, engine_active_rule_count(b),
           b->trace_count, b->error_count, b->conflicts,
           b->compressed_logs, b->rejected_writes);
    {
        char tstat[256];
        engine_type_stats(b, tstat, sizeof(tstat));
        printf("类型系统：%s\n", tstat);
    }
    engine_prof_report();
    free(cases);

    rc = (mismatch > 0) ? 2 : 0;
    seed_destroy(b);
    return rc;
}

/* audit：外部接口——读一段 x86-64 汇编，做寄存器状态推演并出文言判词。
 * 这一步不改训练数据，只是用已固化的 ABI 公理去判一份具体代码。 */
static int run_audit(const char *path, const char *outdir)
{
    Brain *b = seed_init();
    int rc;
    if (!b) return 1;
    engine_load_seed_rules(b);
    git_store_load_rules(b, "cold_repo");
    engine_retype_all(b);
    printf("\n========== 0. 公理就位 ==========\n");
    printf("规则=%d 符号=%d（ABI 公理来自冷记忆，与内核法则同库同签名）\n",
           b->rule_count, b->symbol_count);
    rc = asm_probe_audit(b, path, outdir);
    seed_destroy(b);
    return rc < 0 ? 1 : 0;
}

/* compress：把复杂因果串压成「成语」槽，并报告压缩率 */
static int run_compress(const char *text)
{
    char out[8192];
    int changed = 0;
    size_t a, c;
    if (!text) return 1;
    if (memory_compress_log(text, out, sizeof(out), &changed) != 0) return 1;
    a = strlen(text); c = strlen(out);
    printf("原始(%zu字节): %s\n", a, text);
    printf("压缩(%zu字节): %s\n", c, out);
    printf("命中字典: %s | 压缩率: %.1f%%\n",
           changed ? "是" : "否(简单逻辑原样落盘)",
           a ? 100.0 * (1.0 - (double)c / (double)a) : 0.0);
    return 0;
}

/* decompress：把「成语」槽还原成原始因果串 */
static int run_decompress(const char *text)
{
    char out[8192];
    if (!text) return 1;
    if (memory_decompress_log(text, out, sizeof(out)) != 0) return 1;
    printf("槽文本  : %s\n", text);
    printf("还原文本: %s\n", out);
    return 0;
}

/* roundtrip：压缩→解压逐字节比对，证明语义级无损 */
static int run_roundtrip(const char *text)
{
    char stage[8192], back[8192];
    int ok;
    if (!text) return 1;
    ok = memory_roundtrip_check(text, stage, sizeof(stage), back, sizeof(back));
    printf("原文    : %s\n", text);
    printf("压缩    : %s\n", stage);
    printf("还原    : %s\n", back);
    printf("[无损校验] %s（原始%zu字节 → 压缩%zu字节）\n",
           ok == 0 ? "通过：逐字节一致" : "失败：出现偏差",
           strlen(text), strlen(stage));
    return ok == 0 ? 0 : 2;
}

static void usage(const char *prog)
{
    printf("用法:\n");
    printf("  %s                             运行内置种子演示\n", prog);
    printf("  %s train <文件>                从案例文件训练种子\n", prog);
    printf("  %s train -                     从标准输入训练种子\n", prog);
    printf("  %s say <主体|谓词|客体> [...]  投喂事实，让种子用自然语言讲出推理\n", prog);
    printf("  %s explain <主体|谓词|客体>    让种子解释凭什么能得出某结论\n", prog);
    printf("  %s audit <汇编.s> [卷宗目录]   指令级推演：寄存器记账→规则推演→判词\n", prog);
    printf("  %s report                      让种子报告自己知道什么\n", prog);
    printf("  %s compress <文本>             文言文压缩：复杂因果→「成语」槽\n", prog);
    printf("  %s decompress <文本>           按需解压：「成语」槽→原始因果串\n", prog);
    printf("  %s roundtrip <文本>            无损自检：压缩→解压逐字节比对\n", prog);
    printf("  %s archive [clean]             两层归档：.tar 归档库 + .xz 压缩库\n", prog);
    printf("                                （默认保留分片；加 clean 则归档后清理旧分片）\n");
    printf("案例格式见 docs/SPEC.md 与 train.c 顶部注释；示例见 train_cases.example.txt\n");
}

int main(int argc, char **argv)
{
    if (argc == 1) return run_demo();
    if (argc == 3 && strcmp(argv[1], "train") == 0) return run_train(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "say") == 0) return run_say(argc, argv);
    if (argc == 3 && strcmp(argv[1], "explain") == 0) return run_explain(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "audit") == 0)
        return run_audit(argv[2], argc >= 4 ? argv[3] : "cold_repo/asm_cases");
    if (argc == 2 && strcmp(argv[1], "report") == 0) return run_report();
    if (argc == 3 && strcmp(argv[1], "compress") == 0) return run_compress(argv[2]);
    if (argc == 3 && strcmp(argv[1], "decompress") == 0) return run_decompress(argv[2]);
    if (argc == 3 && strcmp(argv[1], "roundtrip") == 0) return run_roundtrip(argv[2]);
    if (argc == 2 && strcmp(argv[1], "archive") == 0) return memory_pack_logs(0);
    if (argc == 3 && strcmp(argv[1], "archive") == 0 &&
        strcmp(argv[2], "clean") == 0) return memory_pack_logs(1);
    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        usage(argv[0]);
        return 0;
    }
    usage(argv[0]);
    return 1;
}
