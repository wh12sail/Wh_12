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

#ifndef AIC_H
#define AIC_H

#include <stddef.h>
#include <stdio.h>
#include <time.h>

/* ---------------- 编译期容量 ---------------- */
#define AIC_TEXT_CAP       64
#define AIC_ORIGIN_CAP     192
/* 真实内核源码收割会一次带来上千个符号与事实（每个调用点 4~6 条），
 * 容量按"一份内核子集"给足；Brain 在堆上 calloc，不走栈。
 *
 * 第六步把 fs/ 与 mm/ 各抽 500 个文件后，事实破万、规则上千，
 * 旧上限（符号4096/事实8192/规则192/轨迹4096）会被静默截断——
 * 截断比崩溃更危险：它让"训练通过"变成一句假话。 */
#define AIC_SYMBOL_CAP     131072
#define AIC_FACT_CAP       65536
#define AIC_RULE_CAP       8192
#define AIC_PREMISE_CAP    4
#define AIC_BIND_CAP       4
#define AIC_TRACE_CAP      65536
#define AIC_ERROR_CAP      64
#define AIC_CASE_MARK_CAP  8      /* 每条规则最多记住 8 个确认/反例案例 */
#define AIC_EXP_CAP        96
#define AIC_LOG_SHARD_CAP  (64u * 1024u)
#define AIC_REFUTE_STEP    25     /* 每个反例削去的证据计数 */
/* 收敛阈值：一条法则在真实案例上跑通满 N 次之后，任何与它同构（谓词、
 * 变量绑定模式全同，只有常量不同）的自举候选都不再入库——多一条同构规则
 * 不增加任何信息，只会让规则库无限膨胀、回归基线无法固定。 */
#define AIC_CONVERGENCE_THRESHOLD 100

/* 符号 ID 从 1 开始；0 保留为通配/未绑定 */
#define AIC_WILDCARD 0
#define AIC_VAR_X    (-1)
#define AIC_VAR_Y    (-2)
#define AIC_VAR_Z    (-3)
#define AIC_VAR_W    (-4)

/* 变量判定与槽位：X->0, Y->1, Z->2, W->3 */
#define AIC_IS_VAR(v)   ((v) <= AIC_VAR_X && (v) >= AIC_VAR_W)
#define AIC_VAR_SLOT(v) (-(v) - 1)

/* ---------------- 论元域类型（第三步：类型签名） ----------------
 * 类型只回答一个问题：两个类型是否相容。
 * 未声明/无法判定一律 TYPE_ANY —— 类型未知不等于类型不符，
 * 这是开放世界，与"没有记录 ≠ 已知为假"是同一条纪律。
 */
typedef enum {
    TYPE_ANY = 0,        /* 未知：不设防，任何类型都相容 */
    TYPE_ENTITY,         /* 泛实体：比它更细的任何类型都相容 */
    TYPE_FILE,
    TYPE_SOURCE,         /* 源码是文件的一种 */
    TYPE_PROCESS,
    TYPE_SERVICE,        /* 服务是进程的一种 */
    TYPE_MODULE,
    TYPE_DEVICE,
    TYPE_HOST,
    TYPE_REGISTER,
    TYPE_INSTRUCTION,
    TYPE_NUMBER,
    TYPE_ANIMAL,
    /* --- 内核域（第四步：真实源码收割）---
     * 这几个类型不是造出来的分类爱好，是 C 语法形态直接决定的：
     *   kmalloc(...) 的返回值只能是"指针"；
     *   mutex_lock(&sbi->s_bitmap_lock) 的实参只能是"锁"；
     *   锁在 C 里就是个句柄/地址，所以"锁是指针"是真实的子类型关系；
     *   IS_ERR / ERR_PTR 产出的是"错误码"，可当数值比较（"错误码是数值"）；
     *   "操作"是调用点实例，"函数"是函数名本身——两者不是一回事：
     *   kmalloc 分配出指针是错的，kmalloc@quota_tree.c:117 分配出指针才对。 */
    TYPE_OP,             /* 操作：某个调用点实例 */
    TYPE_POINTER,        /* 指针：内存地址句柄 */
    TYPE_LOCK,           /* 锁：句柄，是指针的一种 */
    TYPE_ERRCODE,        /* 错误码：负的 errno，是数值的一种 */
    TYPE_FUNC            /* 函数：函数名本身 */
} AicType;

/* ---------------- 模块1：极简符号与 Arena ---------------- */
typedef struct {
    int      id;
    int      type;                     /* 1=实体（主体/客体） 2=谓词 */
    int      dtype;                    /* 实体的域类型 AicType；谓词恒为 TYPE_ANY */
    int      arg1_type;                /* 谓词签名：主语要求的域类型 */
    int      arg2_type;                /* 谓词签名：宾语要求的域类型 */
    char     text[AIC_TEXT_CAP];
    char     origin[AIC_ORIGIN_CAP];   /* 强制溯源 */
    time_t   created_at;
} Symbol;

typedef struct {
    int tri[3];                        /* 主体 / 谓词 / 客体 */
    int polarity;                      /* +1 真，-1 假 */
    int origin_rule;                   /* 推出它的规则；-1=外部输入/发散 */
    char origin[AIC_ORIGIN_CAP];       /* 元规则3：事实也必须可追溯 */
    /* 类型合法性缓存：签名一旦确定，同一条事实的判定结果就不会变。
     * 内层循环里每条事实都重算一遍签名与子类型关系，是纯浪费——
     * 签名变更时由 engine_index_sync 统一置脏重算。 */
    unsigned char ty_checked;
    unsigned char ty_bad;
} Fact;

typedef struct {
    unsigned char *buffer;
    size_t capacity;
    size_t offset;
} Arena;

/* 枚举游标：记住"上一组解"与"是否已开始"，供跨轮续接。
 * layer/base 是增量模式：只枚举 layer 层用了 base 之后新事实的组合，
 * 其余层照常——这样一条已饱和的规则不会被几十条无关新事实逼着重跑全解。 */
typedef struct {
    int choice[AIC_PREMISE_CAP];
    int started;
    int layer;      /* -1 = 不限制；否则该层只允许 base 之后的事实 */
    int base;
} EnumState;

/* ---------------- 模块2：规则与推理轨迹 ---------------- */
typedef struct {
    char rule_id[32];
    int  premises[AIC_PREMISE_CAP][3];
    int  premise_polarity[AIC_PREMISE_CAP];  /* +1 正常前提；-1 否定前提（除非…） */
    int  premise_count;
    int  conclusion[3];
    int  conclusion_polarity;
    int  var_type[AIC_BIND_CAP];       /* 变量 X/Y/Z/W 的域类型约束，由谓词签名推导 */
    int  type_conflict;                /* 1=签名自相矛盾，该规则永远不可能触发 */
    char type_note[160];               /* 矛盾说明，供报告与调试 */
    char origin[AIC_ORIGIN_CAP];
    int  verified_count;               /* 证据计数，不是权重 */
    /* 实战计数：这条法则在真实案例上成功推出过多少次结论。
     * 与 verified_count 分开——后者是课程/自举给的证据权重，参与决策；
     * 这个只记录"跑通过几回"，不参与任何判定，纯粹是知识资产的账本。 */
    int  support_count;
    int  refute_count;                 /* 反例计数：证伪一次削一次 */
    int  active;
    int  candidate;                    /* 自举候选规则：1=尚未固化 */
    int  confirmations;                /* 独立案例确认次数（按案例去重） */
    char source_case[32];              /* 产生该候选的案例，防止自我确认 */
    char confirm_case[AIC_CASE_MARK_CAP][24];  /* 已确认过的案例，防止同一案例刷两次 */
    char refute_case[AIC_CASE_MARK_CAP][24];   /* 已记录的反例案例 */
    /* 枚举进度存档：前向链接每推出一条结论就要重扫全部规则，
     * 旧实现每次都从第一个绑定组合重来，已饱和的规则被反复空跑。
     * 进度跨调用保存，事实库没发生结构性变化就接着上次往下走。 */
    EnumState es;                      /* 枚举游标（可跨轮续接） */
    int      enum_valid;               /* 1=游标有效，可续接 */
    int      enum_finished;            /* 1=已枚举到底，且此后没出现过相关新事实 */
    int      enum_seen_n;              /* 已检查过的事实边界（饱和后只查新增那段） */
    unsigned enum_epoch;               /* 事实库结构性变化的版本号（回撤/清空才递增） */
} Rule;

typedef struct {
    int  step;
    int  fired_rule;                   /* -1=外部/发散 */
    int  conclusion[3];
    int  polarity;
    int  bind[AIC_BIND_CAP];           /* 触发时的变量绑定，供自举归纳 */
    char note[96];
} TraceStep;

/* 经验池：把"本案例推出的结论 + 直接原因"沉淀下来，
 * 供跨案例最小一般化（去常量留变量）使用。 */
typedef struct {
    char case_id[32];
    int  tri[3];
    int  polarity;
    int  cause[3];                     /* 直接原因前提（已按绑定实例化） */
} ExpItem;

/* ---------------- 模块3：错误经验四字段 ---------------- */
typedef struct {
    char case_id[32];
    char wrong_reason[256];
    char logical_flaw[256];
    char fix_plan[256];
    char correct_chain[256];
} ErrorTrace;

/* ---------------- 阶段2：外部投喂的训练案例 ----------------
 * 外部程序把结构化案例写入文件或 stdin，种子读取后执行因果式教学：
 * 投喂事实 -> 推理 -> 对比预期 -> 正向固化 / 反向记录四字段并生成修正规则。
 */
#define AIC_TRAIN_FACT_CAP 8
#define AIC_TRAIN_CASE_CAP 16384  /* 一次训练最多装载的案例数（真实源码收割可达数千例） */

typedef struct {
    char case_id[32];
    int  is_positive;                       /* 1=正向案例，0=反向纠错案例 */
    int  fact_count;
    int  facts[AIC_TRAIN_FACT_CAP][3];      /* 已 intern 的符号 ID */
    int  polarities[AIC_TRAIN_FACT_CAP];
    int  expect[3];                         /* 预期结论 */
    int  expect_polarity;
    int  should_infer;                      /* 1=应推出，0=应被门禁抑制 */
    char wrong_reason[256];
    char logical_flaw[256];
    char fix_plan[256];
    char correct_chain[256];
    char fix_rule_id[32];                   /* 非空则生成修正规则 */
    int  rule_premise_count;
    int  rule_premises[AIC_PREMISE_CAP][3];
    int  rule_premise_polarity[AIC_PREMISE_CAP];
    int  rule_conclusion[3];
    int  rule_conclusion_polarity;
    int  generalize;                        /* 1=允许本案例参与跨案例最小一般化 */
    int  expect_typerr;                     /* 期望本案例产生的类型拒写入数；-1=不检查 */
    int  refute_count;                      /* REFUTE= 点名的被证伪规则 */
    char refute[4][32];
} TrainCase;

/* 索引向量：谓词桶。用连续数组而不是链表——
 * 续接枚举要从"上次解之后"开始，链表得从头走一遍才到得了那里，
 * 数组可以二分。这一处差别就是 174 亿次扫描和 2 亿次扫描的差别。 */
typedef struct {
    int *d;
    int  n;
    int  cap;
} IdxVec;

/* ---------------- 热记忆总控 ---------------- */
typedef struct {
    Symbol    symbols[AIC_SYMBOL_CAP];
    int       symbol_count;
    Fact      facts[AIC_FACT_CAP];
    int       fact_count;
    Rule      rules[AIC_RULE_CAP];
    int       rule_count;
    TraceStep trace[AIC_TRACE_CAP];
    int       trace_count;
    ErrorTrace errors[AIC_ERROR_CAP];
    int       error_count;
    ExpItem   exp[AIC_EXP_CAP];
    int       exp_count;
    Arena     arena;
    int       compressed_logs;
    int       rejected_writes;
    int       conflicts;                    /* 正反事实冲突次数 */
    int       type_rejects;                 /* 因论元类型不符被拒写入的事实数 */
    int       type_conflicts;               /* 签名自相矛盾、永不触发的规则数 */
    int       converged_blocked;            /* 因同构收敛而被拦下的候选规则数 */

    /* ---------------- 索引层 ----------------
     * 纯查表，不含权重、打分、概率——索引只回答"谁可能匹配"，
     * 匹配与否仍由合一与类型检查决定，逻辑一个字没改。
     *   ① 谓词 -> 事实链表：前提枚举只走同谓词的事实，不再全表扫描
     *   ② 谓词 -> 规则链表：首前提没有对应事实的规则直接跳过
     *   ③ 结论哈希：判"结论是否已存在"从 O(事实) 降到近似 O(1)
     */
    IdxVec   *pred_vec;                     /* [AIC_SYMBOL_CAP]：谓词 -> 事实下标向量（升序） */
    /* 二级索引：(谓词, 主语) -> 事实。多前提规则的典型形状是
     * X 满足 A、X 满足 B —— 第一层绑定 X 之后，第二层若还去扫全部 B，
     * 就是 509×509 的笛卡尔积。按主语钉住，第二层立刻只剩几条。 */
    int      *pair_head;                    /* [AIC_PAIR_BUCKETS] */
    int      *pair_next;                    /* [AIC_FACT_CAP] */
    /* 符号表哈希：一万多个符号时，逐条 strcmp 的 intern 是 O(n²)，
     * 光建符号表就能吃掉几十秒。名字查表同样是"目录"问题。 */
    int      *sym_head;                     /* [AIC_SYM_BUCKETS] */
    int      *sym_next;                     /* [AIC_SYMBOL_CAP] */
    int      *pred_rule_head;               /* [AIC_SYMBOL_CAP] */
    int      *pred_rule_next;               /* [AIC_RULE_CAP] */
    int      *concl_head;                   /* [AIC_CONCL_BUCKETS] */
    int      *concl_next;                   /* [AIC_FACT_CAP] */
    int       idx_fact_n;                   /* 已收录事实数 */
    int       idx_rule_n;                   /* 已收录规则数 */
    int       idx_dirty;                    /* 事实被移动/清空，必须重建 */
    int       fact_type_stale;              /* 签名变过：事实的类型判定需重算 */
    unsigned  fact_epoch;                   /* 结构性变化计数（回撤/清空） */
    int       induce_from;                  /* 链式归纳已处理到的轨迹位置（只归纳新增对） */
} Brain;

/* ---------------- 模块1：Arena ---------------- */
int    arena_init(Arena *a, size_t capacity);
void   arena_destroy(Arena *a);
void   arena_reset(Arena *a);
void  *arena_alloc(Arena *a, size_t size);

/* ---------------- 模块5：防自毁门禁 ---------------- */
int    guard_check_origin(const char *origin);
int    guard_fact(Brain *b, const Fact *f);
int    guard_rule(Brain *b, const Rule *r);  /* 0=通过，1=与元规则冲突，-1=非法 */

/* ---------------- 模块2.5：论元类型签名（types.c） ----------------
 * 谓词带签名（主语类型 / 宾语类型），变量从签名继承类型约束；
 * 合一阶段一旦类型不符即判失败，事实写入阶段同理。
 * 类型不参与打分，只做"能不能站在这个位置上"的二值判定。
 */
const char *engine_type_name(int t);
int    engine_type_parse(const char *s);            /* 名称/别名 -> AicType；-1=不认识 */
int    engine_type_infer(const char *text);         /* 按词法猜测，猜不出返回 TYPE_ANY */
int    engine_sym_type(const Brain *b, int id);
int    engine_sym_set_type(Brain *b, int id, int t);        /* 显式声明，覆盖猜测 */
int    engine_type_declare(Brain *b, const char *name, int t, const char *origin);
int    engine_pred_sig(const Brain *b, int pred, int *a1, int *a2);
int    engine_pred_set_sig(Brain *b, int pred, int a1, int a2);
int    engine_type_compatible(int declared, int actual);    /* actual 能否满足 declared */
int    engine_type_meet(int a, int c, int *out);            /* 0=可合并，-1=矛盾 */
int    engine_type_violation(const Brain *b, const int tri[3], char *why, size_t cap);
void   engine_rule_typecheck(const Brain *b, Rule *r);      /* 推导 var_type / 查矛盾 */
int    engine_retype_all(Brain *b);                         /* 签名表更新后重算所有规则 */
int    engine_type_seed_sigs(Brain *b);                     /* 内置公理性谓词的签名 */
int    engine_type_stats(const Brain *b, char *out, size_t cap);

/* ---------------- 模块7：指令级寄存器状态推演（asm_probe.c） ----------------
 * 外部接口：读一段 x86-64 AT&T 汇编，把寄存器状态记账成事实，
 * 交给 ABI 公理推演；判词用文言，卷宗写到 outdir。
 * 返回 1=至少一个函数被判致命缺陷，0=无，-1=解析失败。
 */
int asm_probe_audit(Brain *b, const char *path, const char *outdir);

/* ---------------- 模块2：前向链接引擎 ---------------- */
int    engine_sym_find(const Brain *b, const char *text);
int    engine_sym_intern(Brain *b, const char *text, int type, const char *origin);

/* 索引层（engine_index.c 逻辑并入 engine.c）：建立、同步、释放 */
#define AIC_CONCL_BUCKETS 65536
#define AIC_PAIR_BUCKETS  65536
#define AIC_SYM_BUCKETS   262144
int    engine_index_init(Brain *b);
void   engine_index_free(Brain *b);
int    engine_index_sync(Brain *b);
/* 压测计数器：分别统计"扫了多少条事实"和"做了多少次合一"，
 * 这是索引到底降了几个维度的直接证据，不是估算。 */
int    engine_legacy_mode(void);
int    engine_converge_n(void);     /* 收敛阈值；AIC_CONVERGE_N 可覆盖，仅供 A/B 实验 */
void   engine_prof_reset(void);
void   engine_prof_report(void);
const char *engine_sym_text(const Brain *b, int id);
int    engine_fact_assert(Brain *b, const int tri[3], int polarity,
                          int origin_rule, const char *origin);
int    engine_fact_retract(Brain *b, const int tri[3], int polarity);
int    engine_fact_exists(const Brain *b, const int tri[3], int polarity);
void   engine_trace_add(Brain *b, int rule_id, const int con[3], const char *note);
void   engine_trace_add_bound(Brain *b, int rule_id, const int con[3],
                              const int bind[AIC_BIND_CAP], const char *note);
int    engine_forward_step(Brain *b);
void   engine_think(Brain *b, int max_steps);
void   engine_load_seed_rules(Brain *b);
/* 自举：从成功轨迹归纳候选规则、确认晋升、从错误四字段抽象修正规则 */
int    engine_bootstrap(Brain *b, const TrainCase *c, int inference_ok);
/* 证伪：反例削证据计数，削到零自动停用并写回冷记忆 */
int    engine_refute(Brain *b, const char *rule_id, const char *case_id, const char *why);
/* 经验沉淀 + 跨案例最小一般化（去常量留变量） */
int    engine_experience_add(Brain *b, const char *case_id, const int tri[3],
                             int polarity, const int cause[3]);
int    engine_generalize(Brain *b, const char *case_id);
int    engine_active_rule_count(const Brain *b);

/* ---------------- 模块3：双层日志与文言文压缩 ---------------- */
int    memory_open_logs(Brain *b);
int    memory_log_step(Brain *b, const char *raw, char *compressed, size_t cap);
int    memory_compress_log(const char *input, char *output, size_t cap, int *changed);
int    memory_decompress_log(const char *input, char *output, size_t cap);
int    memory_roundtrip_check(const char *input, char *stage, size_t scap,
                              char *back, size_t bcap);   /* 0=无损 */
int    memory_pack_logs(int clean_after);                 /* 两层归档：tar 归档库 + xz 压缩库 */
int    memory_record_error(Brain *b, const char *case_id,
                           const char *wrong_reason, const char *logical_flaw,
                           const char *fix_plan, const char *correct_chain);

/* ---------------- 阶段2：外部训练接口 ---------------- */
int train_parse_file(Brain *b, const char *path, TrainCase *cases, int cap);
int train_parse_stream(Brain *b, FILE *fp, TrainCase *cases, int cap);
int train_run_case(Brain *b, const TrainCase *c);
int train_run(Brain *b, TrainCase *cases, int count);

/* ---------------- 模块6：基于知识的自然语言生成 ----------------
 * 所有文本从符号/事实/规则/轨迹现场组装，不存储成品句子。 */
int    nlg_triple_text(const Brain *b, const int tri[3], char *out, size_t cap);
int    nlg_rule_text(const Brain *b, const Rule *r, char *out, size_t cap);
int    nlg_rule_classic(const Brain *b, const Rule *r, char *out, size_t cap);
int    nlg_explain(const Brain *b, const int con[3], const int *bind,
                   char *out, size_t cap);
int    nlg_why(const Brain *b, const int con[3], char *out, size_t cap);
int    nlg_report(const Brain *b, char *out, size_t cap);

/* ---------------- 模块4：Git 静默交互 ---------------- */
int    git_store_commit_rule(const Brain *b, const char *repo,
                             const char *rule_id, const char *body);
int    git_store_tag_error(const char *repo, const char *error_id);
int    git_store_cleanup_branches(const char *repo);
int    git_store_load_rules(Brain *b, const char *repo);   /* 冷记忆回载 */

#endif
