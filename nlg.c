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

/* nlg.c —— 自然语言生成模块（基于知识的受控生成）
 *
 * 设计原则：种子不存储任何"成品句子"。所有文本都从 Brain 的符号表、
 * 事实、规则与推理轨迹现场组装。谓词到中文的映射是一套小型语法词典，
 * 变量绑定(X/Y)还原成具体符号，解释文本回溯事实的溯源规则。
 *
 * 这与大模型式自由创作不同——符号主义系统只做"有据可查的生成"：
 * 每一句话都能对应到一条规则或一条事实，绝不编造。
 */
#include "aic.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* 安全追加：在 buf 末尾追加格式化文本，自动计算剩余空间。 */
static void app(char *buf, size_t cap, const char *fmt, ...)
{
    size_t len = strlen(buf);
    va_list ap;
    if (len + 1 >= cap) return;
    va_start(ap, fmt);
    vsnprintf(buf + len, cap - len, fmt, ap);
    va_end(ap);
}

/* 谓词中文映射表：三元组 (主体, 谓词, 客体) -> 自然语序。
 * {S}=主体占位，{O}=客体占位；未收录的谓词退回通用语序 "S 的 P 是 O"。 */
typedef struct {
    const char *pred;
    const char *pattern;
} PredPattern;

static const PredPattern PRED_PATTERNS[] = {
    { "支持",       "{S}支持{O}" },
    { "属于",       "{S}属于{O}" },
    { "基于微架构", "{S}基于{O}微架构" },
    { "能编译",     "{S}能编译{O}" },
    { "可编译出",   "{S}可以编译出{O}" },
    { "覆写",       "{S}覆写了{O}" },
    { "入栈",       "{S}把{O}压栈保存" },
    { "出栈",       "{S}从栈上恢复{O}" },
    { "破坏",       "{S}破坏了{O}" },
    { "栈平衡",     "{S}的栈是平衡的" },
    { "栈差",       "{S}返回时栈上多出{O}字节" },
    { "未复",       "{S}未复原{O}" },
    { "失齐于",     "{S}在{O}处未按 16 字节对齐" },
    { "违反",       "{S}违反了{O}" },
    { "存在",       "{S}存在{O}" },
    { "含指令",     "{S}含有{O}指令" },
    { "含",         "{S}含有{O}" },
    { "由",         "{S}由{O}" },
    { "使用",       "{S}使用{O}" },
    { "建立",       "{S}建立了{O}" },
    { "遵循",       "{S}遵循{O}规范" },
    { "含寻址",     "{S}含有{O}寻址方式" },
    { "做",         "{S}执行了{O}" },
    { "产出",       "{S}产出{O}" },
    { "成为",       "{S}成为{O}" },
    { "链接为",     "{S}被链接为{O}" },
    { "编译为",     "{S}被编译为{O}" },
    { "链接成",     "{S}链接成{O}" },
    { "经编译",     "{S}经编译成为{O}" },
    { "派生",       "{S}派生出{O}" },
    { "先创建",     "{S}首先创建{O}" },
    { "先于中断",   "{S}在中断之前执行{O}" },
    { "先执行",     "{S}首先执行{O}" },
    { "调用",       "{S}调用了{O}" },
    { "进入",       "{S}进入{O}" },
    { "尝试",       "{S}尝试{O}" },
    { "寻找",       "{S}寻找{O}" },
    { "运行",       "{S}运行{O}" },
    { "交给",       "{S}把控制权交给{O}" },
    { "厂商",       "{S}的厂商是{O}" },
    { "是",         "{S}是{O}" },
    { "需二次核验", "{S}需要二次核验{O}" },
    { "同源",       "{S}与{O}同源" },
    { "哈希一致",   "{S}与{O}哈希一致" },
    { "实体一致",   "{S}与{O}实体一致" },
    /* 内核域：第五步真实源码收割后才进来的谓词。
     * 缺了它们，白文会退化成"某物的位于是某物"这种机翻腔——
     * 生成链路本身没坏，是词典没收这一域的词。 */
    { "位于",       "{S}位于{O}" },
    { "可访问",     "{S}可访问{O}" },
    { "挂载于",     "{S}挂载于{O}" },
    { "分配出",     "{S}分配出{O}" },
    { "释放",       "{S}释放{O}" },
    { "满足",       "{S}满足{O}" },
    { "执行",       "{S}执行{O}" },
    { "加锁于",     "{S}对{O}加锁" },
    { "解锁于",     "{S}对{O}解锁" },
    { "可",         "{S}可以{O}" },
    { "安全",       "{S}对{O}是安全的" },
    { "依赖",       "{S}依赖{O}" },
    { "驻留",       "{S}驻留于{O}" },
    { "装载进",     "{S}装载进{O}" },
    { "初始化",     "{S}初始化{O}" },
    { "可运行",     "{S}可运行{O}" },
    { "可运行于",   "{S}可运行于{O}" },
    { "接在",       "{S}接在{O}" },
    { "共享带宽",   "{S}与{O}共享带宽" }
};

/* 文言铭文词典：谓词 -> 文言短语。
 *
 * 这不是自由创作，是"同一命题的两种文体"：语序、虚词可换，论元一个不许动。
 * 未收录的谓词一律退回白话并在铭文末尾标注〔白〕——宁可承认没雅译，
 * 也不生造一个看起来像文言、实则语义漂移的说法。
 * 变量在铭文里称"某/彼/此/它"，按 X/Y/Z/W 槽位对应，保证同一规则内指代一致。 */
static const PredPattern CLASSIC_PATTERNS[] = {
    { "分配出",     "{S}生{O}" },
    { "释放",       "{S}释{O}" },
    { "执行",       "{S}行{O}" },
    { "满足",       "{S}具{O}" },
    { "可",         "{S}可{O}" },
    { "安全",       "{S}安{O}" },
    { "加锁于",     "{S}施锁于{O}" },
    { "解锁于",     "{S}释锁于{O}" },
    { "位于",       "{S}在{O}" },
    { "挂载于",     "{S}悬于{O}" },
    { "含",         "{S}含{O}" },
    { "含指令",     "{S}含{O}之令" },
    { "含寻址",     "{S}具{O}之寻址" },
    { "产出",       "{S}出{O}" },
    { "编译为",     "{S}编译为{O}" },
    { "经编译",     "{S}经编译为{O}" },
    { "链接为",     "{S}链为{O}" },
    { "链接成",     "{S}链成{O}" },
    { "调用",       "{S}呼{O}" },
    { "进入",       "{S}入{O}" },
    { "依赖",       "{S}恃{O}" },
    { "由",         "{S}出于{O}" },
    { "成为",       "{S}为{O}" },
    { "同源",       "{S}与{O}同出" },
    { "哈希一致",   "{S}与{O}合契" },
    { "实体一致",   "{S}与{O}同体" },
    { "需二次核验", "{S}待{O}再验" },
    { "属于",       "{S}属{O}" },
    { "支持",       "{S}持{O}" },
    { "使用",       "{S}用{O}" },
    { "建立",       "{S}立{O}" },
    { "遵循",       "{S}遵{O}" },
    { "派生",       "{S}演{O}" },
    { "尝试",       "{S}试{O}" },
    { "寻找",       "{S}求{O}" },
    { "运行",       "{S}行{O}" },
    { "交给",       "{S}授{O}" },
    { "是",         "{S}即{O}" },
    { "厂商",       "{S}之匠为{O}" },
    { "接在",       "{S}接于{O}" },
    { "共享带宽",   "{S}与{O}共其带宽" },
    { "初始化",     "{S}始{O}" },
    { "执行模型",   "{S}行{O}之模" },
    { "格式",       "{S}其式为{O}" },
    { "用宽度",     "{S}用{O}之宽" },
    { "用寄存器",   "{S}用{O}之器" },
    { "可运行于",   "{S}可运于{O}" },
    { "可运行",     "{S}可运{O}" },
    { "可访问",     "{S}可及{O}" },
    { "可达",       "{S}可至{O}" },
    { "可编译出",   "{S}可编译出{O}" },
    /* --- x86-64 ABI 域（指令级审计）---
     * 这几个谓词的主语恒为某函数的指令序列，宾语是寄存器或约定名，
     * 用文言只需换语序：入栈=存于栈，出栈=复于栈，破坏=坏其旧。 */
    { "覆写",       "{S}覆{O}之旧" },
    { "入栈",       "{S}存{O}于栈" },
    { "出栈",       "{S}复{O}于栈" },
    { "破坏",       "{S}坏{O}" },
    { "栈平衡",     "{S}举栈有度" },
    { "栈差",       "{S}遗{O}字节于栈" },
    { "未复",       "{S}未复{O}" },
    { "失齐于",     "{S}失齐于{O}" },
    { "违反",       "{S}违{O}之约" },
    { "存在",       "{S}有{O}" },
    { "能编译",     "{S}能编译{O}" },
    { "装载进",     "{S}载入{O}" },
    { "驻留",       "{S}驻于{O}" },
    { "最终落在",   "{S}终在{O}" },
    { "需编译",     "{S}待编译{O}" },
    { "需人工审批", "{S}待{O}人审" },
    { "通过审计",   "{S}已过{O}之审" },
    { "绑定",       "{S}系于{O}" },
    { "类型系统",   "{S}之类型系为{O}" },
    { "类型检查",   "{S}之检为{O}" },
    { "特性",       "{S}之性为{O}" },
    { "可移植性",   "{S}之可移为{O}" },
    { "属于核心类型", "{S}属{O}之核" },
    { "做",         "{S}为{O}" },
    { "用",         "{S}用{O}" },
    { "先创建",     "{S}先立{O}" },
    { "先于中断",   "{S}先于中断行{O}" },
    { "先执行",     "{S}先行{O}" }
};

/* 逐字符扫描 {S}/{O} 占位符，安全拼接到 out。
 * 返回 0 表示命中了词典，-1 表示该谓词未收录、走了白话兜底。 */
static int apply_pattern_ex(char *out, size_t cap, const char *s,
                            const char *pred, const char *o,
                            const PredPattern *tbl, size_t tn)
{
    size_t i, k = 0, pat_i;
    const char *pat = NULL;
    for (i = 0; i < tn; i++) {
        if (strcmp(pred, tbl[i].pred) == 0) {
            pat = tbl[i].pattern;
            break;
        }
    }
    if (!pat) {
        snprintf(out, cap, "%s的%s是%s", s, pred, o);
        return -1;
    }
    for (pat_i = 0; pat[pat_i] && k + 1 < cap; ) {
        const char *ins = NULL;
        size_t adv = 1;
        if (pat[pat_i] == '{' && pat[pat_i + 1] == 'S' && pat[pat_i + 2] == '}') {
            ins = s; adv = 3;
        } else if (pat[pat_i] == '{' && pat[pat_i + 1] == 'O' && pat[pat_i + 2] == '}') {
            ins = o; adv = 3;
        }
        if (ins) {
            while (*ins && k + 1 < cap) out[k++] = *ins++;
        } else {
            out[k++] = pat[pat_i];
        }
        pat_i += adv;
    }
    out[k] = '\0';
    return 0;
}

static void apply_pattern(char *out, size_t cap, const char *s,
                          const char *pred, const char *o)
{
    apply_pattern_ex(out, cap, s, pred, o,
                     PRED_PATTERNS,
                     sizeof(PRED_PATTERNS) / sizeof(PRED_PATTERNS[0]));
}

/* 变量槽位：X=-1->0, Y=-2->1, Z=-3->2, W=-4->3；非变量返回 -1 */
static int slot_of(int v)
{
    if (v <= AIC_VAR_X && v >= AIC_VAR_W) return -v - 1;
    return -1;
}

/* 把可能含变量的 tri 渲染成文本。bind 为 NULL 时变量显示为"某物"。 */
static void tri_to_text(const Brain *b, const int tri[3], const int *bind,
                        char *out, size_t cap)
{
    char s[AIC_TEXT_CAP + 16], o[AIC_TEXT_CAP + 16];
    const char *pred = engine_sym_text(b, tri[1]);
    int sa = slot_of(tri[0]), so = slot_of(tri[2]);

    if (sa >= 0) {
        snprintf(s, sizeof(s), "%s",
                 (bind && bind[sa] > 0) ? engine_sym_text(b, bind[sa]) : "某物");
    } else {
        snprintf(s, sizeof(s), "%s", engine_sym_text(b, tri[0]));
    }

    if (so >= 0) {
        snprintf(o, sizeof(o), "%s",
                 (bind && bind[so] > 0) ? engine_sym_text(b, bind[so]) : "某物");
    } else if (tri[2] == AIC_WILDCARD) {
        snprintf(o, sizeof(o), "%s", "任意对象");
    } else {
        snprintf(o, sizeof(o), "%s", engine_sym_text(b, tri[2]));
    }
    apply_pattern(out, cap, s, pred, o);
}

/* ---------------- 公开接口 ---------------- */

int nlg_triple_text(const Brain *b, const int tri[3], char *out, size_t cap)
{
    if (!b || !tri || !out) return -1;
    tri_to_text(b, tri, NULL, out, cap);
    return 0;
}

/* 规则 -> 中文条件句。单前提/多前提分别叙述，末尾附证据计数。 */
int nlg_rule_text(const Brain *b, const Rule *r, char *out, size_t cap)
{
    int i;
    if (!b || !r || !out) return -1;
    out[0] = '\0';
    app(out, cap, "规则%s指出：", r->rule_id);
    for (i = 0; i < r->premise_count; i++) {
        char pre[256];
        tri_to_text(b, r->premises[i], NULL, pre, sizeof(pre));
        if (r->premise_polarity[i] == -1) {
            if (i == 0) app(out, cap, "若【不存在 %s】", pre);
            else        app(out, cap, "，且【不存在 %s】", pre);
        } else {
            if (i == 0) app(out, cap, "若【%s】", pre);
            else        app(out, cap, "，且【%s】", pre);
        }
    }
    {
        char pre[256];
        tri_to_text(b, r->conclusion, NULL, pre, sizeof(pre));
        if (r->conclusion_polarity == -1) app(out, cap, "，则【%s不成立】", pre);
        else                              app(out, cap, "，则【%s】", pre);
    }
    if (r->refute_count > 0)
        app(out, cap, "。（已获 %d 次证据核验，另被 %d 个反例削证）",
            r->verified_count, r->refute_count);
    else if (r->verified_count > 0)
        app(out, cap, "。（已获 %d 次证据核验）", r->verified_count);
    else
        app(out, cap, "。");
    return 0;
}

/* ---------------- 文言铭文 ----------------
 *
 * 规则落到冷记忆时，除了结构化字段，还要留一段人能读的"铭"。
 * 白话由 nlg_rule_text 逐句对应规则生成；文言由同一套论元 + 文言词典改写。
 * 两条路线共享同一份三元组，所以绝不可能出现"铭文说了一套、规则做了一套"。
 */
static const char *classic_var_name(int slot)
{
    static const char *names[AIC_BIND_CAP] = { "某", "彼", "此", "它" };
    if (slot < 0 || slot >= AIC_BIND_CAP) return "某";
    return names[slot];
}

static void tri_to_text_classic(const Brain *b, const int tri[3],
                                char *out, size_t cap, int *white)
{
    char s[AIC_TEXT_CAP + 16], o[AIC_TEXT_CAP + 16];
    const char *pred = engine_sym_text(b, tri[1]);
    int sa = slot_of(tri[0]), so = slot_of(tri[2]);

    if (sa >= 0) snprintf(s, sizeof(s), "%s", classic_var_name(sa));
    else         snprintf(s, sizeof(s), "%s", engine_sym_text(b, tri[0]));

    if (so >= 0) snprintf(o, sizeof(o), "%s", classic_var_name(so));
    else if (tri[2] == AIC_WILDCARD) snprintf(o, sizeof(o), "%s", "万物");
    else snprintf(o, sizeof(o), "%s", engine_sym_text(b, tri[2]));

    if (apply_pattern_ex(out, cap, s, pred, o,
                         CLASSIC_PATTERNS,
                         sizeof(CLASSIC_PATTERNS) / sizeof(CLASSIC_PATTERNS[0])) != 0
        && white)
        *white = 1;
}

/* 规则 -> 文言铭文。句式固定：凡<前提>，<前提>，则<结论>。
 * 否定前提写成"无…"，否定结论写成"则无…"，与白话版一一对应。 */
int nlg_rule_classic(const Brain *b, const Rule *r, char *out, size_t cap)
{
    int i, white = 0;
    if (!b || !r || !out) return -1;
    out[0] = '\0';
    app(out, cap, "凡");
    for (i = 0; i < r->premise_count; i++) {
        char pre[320];
        tri_to_text_classic(b, r->premises[i], pre, sizeof(pre), &white);
        if (r->premise_polarity[i] == -1)
            app(out, cap, "%s无%s", i ? "，" : "", pre);
        else
            app(out, cap, "%s%s", i ? "，" : "", pre);
    }
    {
        char con[320];
        tri_to_text_classic(b, r->conclusion, con, sizeof(con), &white);
        if (r->conclusion_polarity == -1) app(out, cap, "，则无%s。", con);
        else                              app(out, cap, "，则%s。", con);
    }
    if (white) app(out, cap, "〔此类谓词未雅译，姑以白文〕");
    return 0;
}

/* 根据证据计数生成置信措辞——不是权重，只是被独立核验过几次。 */
static void confidence_phrase(int verified, char *out, size_t cap)
{
    if (verified >= 100)
        snprintf(out, cap, "此为元规则，久经核验");
    else if (verified >= 2)
        snprintf(out, cap, "此结论已获多次独立证据支持");
    else if (verified == 1)
        snprintf(out, cap, "此结论已获一次证据支持");
    else
        snprintf(out, cap, "此结论仅由单次推理得出，尚需二次核验");
}

/* 解释一个结论：回溯是哪个规则推出的、前提是什么、证据几次。
 * bind 非空时（来自推理轨迹）把规则前提还原成当时绑定的具体符号。 */
int nlg_explain(const Brain *b, const int con[3], const int *bind,
                char *out, size_t cap)
{
    int i, ri = -1;
    char ctext[256];
    const Fact *src = NULL;

    if (!b || !con || !out) return -1;
    tri_to_text(b, con, NULL, ctext, sizeof(ctext));

    for (i = 0; i < b->fact_count; i++) {
        const Fact *f = &b->facts[i];
        if (f->tri[0] == con[0] && f->tri[1] == con[1] && f->tri[2] == con[2]) {
            src = f;
            ri = f->origin_rule;
            break;
        }
    }
    out[0] = '\0';
    if (!src) {
        app(out, cap, "我目前没有观察到【%s】，无法解释它——它既非已知事实，也非任何规则的结论。", ctext);
        return 0;
    }

    app(out, cap, "关于【%s】：", ctext);
    if (ri < 0) {
        app(out, cap, "这是外部直接观察到的事实，无需推理；它带有溯源标记，来源可查。");
        return 0;
    }
    if (ri >= b->rule_count) {
        app(out, cap, "它由规则#%d推出，但该规则已不在当前规则库中。", ri);
        return 0;
    }

    {
        const Rule *r = &b->rules[ri];
        char rtext[1024], conf[128];
        nlg_rule_text(b, r, rtext, sizeof(rtext));
        confidence_phrase(r->verified_count, conf, sizeof(conf));
        if (r->premise_count > 0) {
            char ptext[256];
            tri_to_text(b, r->premises[0], bind, ptext, sizeof(ptext));
            app(out, cap, "我先观察到【%s】。%s%s。因此我推出【%s】。",
                ptext, rtext, conf, ctext);
        } else {
            app(out, cap, "%s%s。因此我推出【%s】。", rtext, conf, ctext);
        }
    }
    return 0;
}

/* 结论模式与具体三元组是否匹配：变量匹配任意符号，常量须相等。 */
static int tri_matches(const int pat[3], const int con[3])
{
    int k;
    for (k = 0; k < 3; k++) {
        if (slot_of(pat[k]) >= 0 || pat[k] == AIC_WILDCARD) continue;
        if (pat[k] != con[k]) return 0;
    }
    return 1;
}

/* 反向解释：给定目标结论，从规则库找"哪条规则能推出它、需要什么前提"。 */
int nlg_why(const Brain *b, const int con[3], char *out, size_t cap)
{
    int i, found = 0;
    char ctext[256];
    if (!b || !con || !out) return -1;
    tri_to_text(b, con, NULL, ctext, sizeof(ctext));
    out[0] = '\0';
    app(out, cap, "关于【%s】：", ctext);

    for (i = 0; i < b->rule_count && found < 3; i++) {
        const Rule *r = &b->rules[i];
        char rtext[1024];
        if (!r->active || r->candidate) continue;
        if (!tri_matches(r->conclusion, con)) continue;
        /* 形式对得上、签名自相矛盾的规则必须说明白，不能拿它当依据 */
        if (r->type_conflict) {
            app(out, cap, " 规则%s 形式上能推出它，但论元类型签名自相矛盾（%s），永不触发。",
                r->rule_id, r->type_note);
            found++;
            continue;
        }
        nlg_rule_text(b, r, rtext, sizeof(rtext));
        if (r->premise_count > 0) {
            char pre[256];
            tri_to_text(b, r->premises[0], NULL, pre, sizeof(pre));
            app(out, cap, " 依据它需要先观察到【%s】。%s", pre, rtext);
        } else {
            app(out, cap, " %s", rtext);
        }
        found++;
    }
    if (found == 0)
        app(out, cap, " 我的规则库中没有任何规则能推出它——按单一证据不终判的纪律，我不会凭空断言。");
    return 0;
}

/* 知识报告：把种子当前"知道什么"用自然语言概括，全部来自 Brain 实际内容。 */
int nlg_report(const Brain *b, char *out, size_t cap)
{
    int i, shown = 0, dead = 0;
    if (!b || !out) return -1;
    for (i = 0; i < b->rule_count; i++)
        if (!b->rules[i].active && b->rules[i].refute_count > 0) dead++;
    out[0] = '\0';
    app(out, cap, "我当前掌握 %d 个符号、%d 条事实、%d 条规则（生效 %d 条，被反例停用 %d 条），"
                  "推理轨迹 %d 步，记录错误经验 %d 条，正反冲突 %d 次。",
        b->symbol_count, b->fact_count, b->rule_count,
        engine_active_rule_count(b), dead, b->trace_count,
        b->error_count, b->conflicts);
    {
        char tstat[256];
        if (engine_type_stats(b, tstat, sizeof(tstat)) == 0)
            app(out, cap, "类型签名的现状：%s。", tstat);
    }
    for (i = 0; i < b->rule_count && shown < 6; i++) {
        const Rule *r = &b->rules[i];
        char rt[1024];
        if (!r->active || r->candidate) continue;
        nlg_rule_text(b, r, rt, sizeof(rt));
        app(out, cap, " 例如，%s", rt);
        shown++;
    }
    return 0;
}
