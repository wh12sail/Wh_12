<!--
CausalNode - Rule-based inference kernel
Copyright (C) 2026 wh12sail <wh_12_sail@outlook.com>
SPDX-License-Identifier: GPL-3.0-or-later
Version: 0.01.0

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

------------------------------------------------------------------
中文说明：本文件是 CausalNode 规则推演内核的一部分，采用 GPLv3 授权。
上述英文声明为具有法律效力的正式文本，本段中文仅为便利阅读，
如与英文原文存在歧义，以英文原文为准。
------------------------------------------------------------------
-->

# AIC Seed Project Specification Baseline

## Document Notes

- `Ai_original.txt`: The outline originally discovered (original version).
- `Ai_revised.txt`: **Revised outline — the current specification baseline**. Compared with the original version it adds "II. Perception and Interaction Layer" and delivery requirement No. 6 (features that cannot be implemented in pure C must be marked `// TODO`; fabricating pseudo-code is forbidden).
- `Ai_build_prompt.txt`: The prompts originally used to generate the five modules of ai1. Note that it describes the sharding strategy as "by size (64 KB) or by inference round" and does not call for an index memory layer, which is inconsistent with the revised outline's "timed sharding every 5/10 minutes + index memory." **The revised outline takes precedence, but these belong to later stages and are not implemented in the current stage.**

> Translator's note: CausalNode is a software rule-inference kernel — not an operating system, not a distribution, not an image, and not an ISO. Occurrences of "kernel" in terms such as "kernel bootstrap" refer to the Linux kernel being studied, not to CausalNode itself.

## Current Stage Goals (Step by Step, Seed First)

Implement only the "seed"-related parts of the outline, so that the seed can be trained externally:

1. Stage 1, seed initialization: minimal seed rules, anti-self-destruction gate, true-random divergence (implemented).
2. Stage 2, iterative seed training: feed structured cases externally and perform causal-style teaching — feed facts, inference, comparison conclusions, the four-field error record, and solidify correction rules into Git. **Current focus.**
3. Perception and interaction layer, index memory layer, Stage 3 authoritative legal-rule foundation, Stage 4 general cognition expansion: **later stages, not implemented in this stage.**

## Training Data

- `train_cases.example.txt`: General case-format example (positive solidification + negative error correction).
- `isa_training.txt`: **The first batch of meaningful real data**, Intel / AMD chip instruction set architectures, taken from the two vendors' official websites (intel.com / amd.com):
  - Zen 5 / Zen 4 microarchitecture -> supports AVX-512 (Ryzen 9000, EPYC 9004)
  - Xeon 6 performance cores -> support AVX-512
  - Negative case: concluding AVX-512 solely from the vendor label (AMD / Intel) is wrong; a second verification of microarchitecture generation / core type is required — consistent with the seed meta-rule "a single piece of evidence is not conclusive" (单一证据不终判).
- `rigor_training.txt`: **Second round: rigor training set** (15 cases). No world knowledge is fed; it targets the seed's own reasoning discipline:
  three-hop four-variable backtracking, negated premises ("unless"), contradiction resolution, counterexample falsification, and cross-case minimal generalization.
  Each case corresponds to a discriminating experiment; see the section "Engine Rigor Upgrade."
- `type_training.txt`: **Third step: argument type signature training set** (8 cases). Cats and files, source code and processes,
  each group paired with a control that changes only one word, with `EXPECT_TYPERR` asserting at which layer the interception occurs;
  see the section "Argument Type Signatures."

## Bootstrap Stage (the Seed Starts Growing Its Own Rules)

- `bootstrap_meta.txt`: Runnable cases for four bootstrap meta-conclusions:
  1. Chain composition: `A→B` and `B→C` recur in successful traces, yielding `A→C`;
  2. Verification promotion: a candidate rule is promoted to a formal rule after confirmation by a second independent piece of evidence;
  3. Error abstraction: a negative case need not write `FIX_RULE`; a correction candidate can be generated automatically from the four fields;
  4. Hypothesize before solidifying: new conclusions first enter the candidate pool and are not written directly into `cold_repo`.
- Implementation location: `engine_bootstrap()` in `engine.c`; `Rule` gains `candidate / confirmations / source_case`, and `TraceStep` gains `bind`.
- Gate adjustment: only verified meta-rules with `verified_count >= 100` have premise-conflict protection; ordinary rules are allowed to derive compatible subsequent conclusions from the same premise, to accommodate chain composition.
- Engine fix: rule matching is changed to iterate over multiple fact bindings of the same rule, rather than matching only the first hit fact.
- Measured: candidate `BOOT_CHAIN_1_BOOT_LOAD_R1` (`X|基于微架构|Zen5 → X|可运行|AVX512程序`, i.e. X is based on the Zen5 microarchitecture → X can run AVX512 programs) was promoted after two independent confirmations, written into `cold_repo` and committed with git; after reload in a new process, `CPU_Z|可运行|AVX512程序` can be derived directly.

## Compilation-Chain Axiom Training (Programming-Domain Knowledge, Not General Corpus)

- `compile_axiom_training.txt`: Trains the seed with the most certain axioms in the compilation domain, 11 cases in total, all with consistent judgments.
  - **The data source is real compilation artifacts**: `evidence/min.c` / `evidence/min.s`, actually generated by gcc 16.2.0 (Debian) on x86_64 with `gcc -S -O0`;
    measured instructions: `movl(6) addl(1) pushq(2) popq(2) movq(2) call(1) ret(2)`; training cases reference only mnemonics that actually appeared.
  - **Compilation-chain axiom**: C source `--gcc -S-->` assembly (`.s`) `--as-->` object file (`.o`) `--ld-->` executable.
  - **Bootstrap axiom**: use an "already working compiler" to compile "the compiler's own C source" into a new compiler, sidestepping the chicken-and-egg problem;
    two-premise rule `X|能编译|C程序 ∧ Y|是|C程序 → X|可编译出|Y` (X can compile C programs ∧ Y is a C program → X can compile Y).
  - **A single piece of evidence is not conclusive** (单一证据不终判): `movl` is an x86 GAS-specific mnemonic and can be conclusive; but `mov` also exists on ARM/RISC-V, so the architecture cannot be concluded — a negative four-field record is written.
  - **Source code is not executable**: C source code cannot be run directly; it must be compiled and linked — a negative four-field record is written.
- **During training the seed bootstrapped 2 rules** (not written by hand): `BOOT_CHAIN_1_CMP_ASM_OBJ` (compiled with -S → becomes an object file),
  `BOOT_CHAIN_2_CMP_OBJ_EXE` (assembly produced → linked into an executable); each was promoted after two independent confirmations and written into cold memory.
- Cross-session verification: after a new process reloads 17 rules, feeding only facts suffices to derive the full compilation-chain conclusion and the bootstrap-axiom conclusion; ARM's `mov` is correctly suppressed.

## Assembly-Language Axiom Training (Programming-Domain Knowledge, Not General Corpus)

- `assembly_training.txt`: Trains the seed with x86-64 AT&T assembly as system knowledge, 21 cases in total, all with consistent judgments (20 positive + 1 negative suppression).
  - **The sole source of facts is real compilation artifacts**: `evidence/asm_core.c` / `evidence/asm_core.s`, actually generated by gcc 16.2.0 (Debian) on x86_64 with
    `gcc -S -O0`; 20 mnemonic kinds measured: `movl(49) movq(14) addl(10) ret(8) pushq(8) popq(7) call(7) leaq(3) jmp(2) cmpl(2) cltq(2) subq(1) subl(1) leave(1) jle(1) jl(1) imull(1) idivl(1) cltd(1) addq(1)`;
    all cases reference only mnemonics and addressing forms that actually appeared; no instructions were fabricated.
  - **Covers five groups of assembly axioms**: (1) instruction classification (`movl`/`movq` → data transfer, `addl`/`imull`/`idivl` → arithmetic, `call` → control flow, `cmpl` → comparison);
    (2) stack frames and the System V AMD64 calling convention; (3) register width and `cltq` sign extension (32-bit `eax` → 64-bit `rax`);
    (4) three addressing modes (`-4(%rbp)` stack-relative, `(%rax)` indirect, `0(,%rax,4)` scaled-index, all from a real array-index implementation);
    (5) architecture specificity: `movl`/`cltq` can conclude x86, while the generic mnemonic `add` cannot (negative four-field record).
  - **During training the seed bootstrapped 1 rule**: `BOOT_CHAIN_1_ASM_FRAME_ABI` (contains instruction `pushq` → establishes a stack frame → follows the System V ABI),
    composed by chain composition from two successful traces, promoted after confirmation by two independent pieces of evidence and written into cold memory — not written by hand.
  - Cross-session verification: after a new process reloads 37 rules, feeding only facts suffices to derive the stack-frame ABI, instruction classification, and architecture attribution; the generic mnemonic `add` is correctly suppressed.
- Note: re-running training regenerates same-named rules and commits them (Git history accumulates); for a clean retrain, first clear `cold_repo/rules/` and then commit once.

## Kernel Bootstrap Axiom Training (Linux 7.3, the Simplest Knowledge on the Most Advanced Target)

- `kernel_bootstrap_training.txt`: Trained on real Linux 7.3 source code, 18 cases all consistent (17 positive + 1 negative suppression).
  - **The sole source of facts is real source code**: `linux-7.3/` (Linux 7.3 "Baby Opossum Posse").
    `Makefile:457 HOSTCC=gcc`, `Makefile:540 CC=$(CROSS_COMPILE)gcc`; the call order at `init/main.c:987 start_kernel()`;
    `init/main.c:681 rest_init()` spawns pid1/kthreadd; `init/main.c:1472 kernel_execve()`; `init/main.c:1621-1624` tries in order
    `/sbin/init /etc/init /bin/init /bin/sh`. No facts were fabricated.
  - **Why "the simplest thing among high-end targets"**: the kernel is the ultimate instance of bootstrapping — compiling the kernel with the host gcc is completely isomorphic to the axiom trained earlier,
    `X|能编译|C程序 ∧ Y|是|C程序 → X|可编译出|Y`; the main startup path `start_kernel → rest_init → kernel_init → kernel_execve`
    is a natural causal chain, perfectly suited to letting the seed grow its own rules using the already mastered "chain composition."
  - **The seed bootstrapped 3 rules** (not written by hand; each promoted after two independent confirmations and written into `cold_repo`):
    `BOOT_CHAIN_1_KERNEL_VMLINUX_ENT` (compiled by HOSTCC → contains `start_kernel`),
    `BOOT_CHAIN_4_KERNEL_IRQ_AFTER_S` (before interrupt `sched_init` → initializes interrupts),
    `BOOT_CHAIN_7_KERNEL_KTHREADD_AF` (creates `kernel_clone` first → spawns `kthreadd`).
    A fourth candidate, `BOOT_CHAIN_10_KERNEL_USERSPACE_`, did not receive a second confirmation and, under the "hypothesize before solidifying" discipline, was not written into the repository.
  - Negative case: the `start_kernel` entry alone cannot conclude that user space has been entered; `kernel_execve` must be seen — consistent with the single-evidence meta-rule.
  - Cross-session verification: after a new process reloads 52 rules, feeding only facts suffices to derive the conclusions of the three bootstrap rules; the negative case is correctly suppressed.

## Multi-Language Axiom Training (C++ / Java / Python / JavaScript)

- `multilang_training.txt`: 16 cases all consistent (12 positive + 4 negative suppression); all facts come from real toolchain artifacts on the machine,
  with source and artifacts stored in `evidence/multilang/`:
  - **C++**: `g++ 16.2.0 -O0 demo.cpp -o demo_cpp`; `file` reports `ELF 64-bit LSB pie executable, x86-64`.
  - **Java**: `javac 25.0.5 Demo.java`; `file` reports `compiled Java class data, version 69.0 (Java SE 25)`.
  - **Python**: `python3 3.13.12`; `python3 -m py_compile demo.py` produces
    `__pycache__/demo.cpython-313.pyc`; `file` reports `Byte-compiled Python module for CPython 3.13 (magic 3571)`.
  - **JavaScript**: `node v22.22.2 (V8 12.4)` executes `demo.js` directly; no separate bytecode file is written to disk.
  - All four produce the result `5` (this fact alone cannot determine the language; see negative case 18).
- **Execution-model / type-system axioms trained**: C/C++ are ahead-of-time compiled to native machine code; Java uses bytecode + JVM; Python is interpreted,
  with `.pyc` bound to a CPython version; JS is JIT-executed by the engine. C/C++/Java check at compile time → static typing; Python/JS check at runtime → dynamic typing.
- **Cross-language transfer (without re-teaching)**: cases `ML_JS_002` and `ML_JAVA_004` themselves write no rules; they directly reuse
  the general rules learned by `ML_PY_003` (runtime → dynamic typing) and `ML_CXX_003` (compile time → static typing), and all judgments are consistent —
  showing that what the seed learns is transferable regularities, not rote memorization case by case.
- **A single piece of evidence is not conclusive** (4 negative cases): bytecode is not Java-exclusive (`.pyc` is too), the `class` keyword is not Java-exclusive (C++ has it),
  ELF is not C-exclusive (C++/Rust/Go all produce it), and identical output `5` cannot determine the language. All record four-field error experience and receive Git tags.
- Cross-session verification: after a new process reloads 64 rules, feeding only facts suffices to derive the four execution-model conclusions for C++/Java/Python/JS and the two transfer conclusions;
  negative cases are correctly suppressed; `say "MyApp.class|格式|Java字节码"` can state in Chinese the chain "Java bytecode → any JVM → write once, run anywhere."
- **Incidentally fixed engine defect**: `case_reset()` failed to set `rule_conclusion_polarity`, leaving the default at 0, which caused rules without `RULE_POLARITY` to derive facts with polarity 0 that did not match `EXPECT` (polarity 1). Changed to default +1.

## Natural-Language Output (the Seed Generates Text Itself, Not Hard-Coded printf)

- New `nlg.c` module: the seed stores no ready-made sentences; all text is assembled on the fly from the symbol table / facts / rules / inference traces.
  - **Predicate grammar dictionary**: `{S}/{O}` placeholder templates render triples into natural Chinese word order (`由→S由O`, `含指令→S含有O指令`,
    `基于微架构→S基于O微架构`, etc., about 30 entries); unlisted predicates fall back to generic word order.
  - **nlg_rule_text**: renders a rule as `规则R指出：若【前提】，且【前提2】，则【结论】（已获 N 次证据核验）` ("Rule R states: if [premise], and [premise 2], then [conclusion] (verified by N pieces of evidence)"),
    with variables X/Y shown as `某物` ("something") to reflect the rule's generality.
  - **nlg_explain**: when explaining a conclusion, it traces back to the source rule and uses the variable bindings in the inference trace to restore the premises to the concrete facts at the time,
    forming a "concrete observation → general rule → concrete conclusion" structure; confidence wording is generated from the evidence count (meta-rule / multiple times / once / single pending verification).
  - **nlg_why**: when a conclusion is unknown, it searches the rule base backwards for "what justifies saying this," listing at most 3 grounds; if none are found, it explicitly refuses to assert out of thin air.
  - **nlg_report**: summarizes the knowledge state and lists rules from the Brain's actual content, not hard-coded statistics.
- Three subcommands (all load cold memory on initialization and use all learned rules):
  - `./aic_seed say <subject|predicate|object> [more facts...]`: feed facts → infer → the seed states the derived conclusion in natural language;
    it remains silent when there is no new conclusion (no fabrication). Measured: feeding `锐龙9000|基于微架构|Zen5` → states `锐龙9000支持AVX512` ("Ryzen 9000 supports AVX512")
    plus a second-level conclusion, with premises restored to concrete facts.
  - `./aic_seed explain <subject|predicate|object>`: if known, gives the provenance chain; if unknown, gives grounds from the rule base (measured: lists three rules for Zen5/Zen4/P-core).
  - `./aic_seed report`: the seed describes its own knowledge state.
- This is "traceable controlled generation" — unlike free creation by large models, every sentence of a symbolic system can be traced back to a rule or fact.

## Semantic-Level Lossless Classical-Chinese Compression Protocol (Completing Outline Module 3)

Outline `Ai_build_prompt.txt` module 3 calls for "dynamic compression + on-demand decompression," "semantic-level lossless compression (classical-Chinese protocol),"
and `.tar.xz` physical packaging. The old implementation only did bidirectional `strstr` replacement — **not lossless**:
if the original text happened to contain the literal of a dictionary idiom (such as "二次核验", "second verification"), it would be wrongly restored, and only the first occurrence of the same long string would be replaced.
This stage rewrites it as a reversible protocol with delimiters and escaping:

- **Delimited slot**: after compression it looks like `「成语」` — the slot preserves the idiom literal (human-readable),
  and the delimiters `「」` let decompression locate it precisely, no longer relying on "searching the whole text for the idiom literal."
- **Escaping**: when the original text already contains `「` (U+300C), compression first writes two consecutive `「`,
  and decompression, on encountering two consecutive opening marks, restores one literal opening mark — guaranteeing that any input is reversible.
- **Only slots are touched, bare text is not**: decompression processes only paired `「...」` and restores via the dictionary;
  slots not found are preserved as-is, never losing information; bare text outside slots (including literals with the same name as an idiom) is not changed by a single character.
- **Descending-order matching**: the dictionary matches in descending order of original-string length, preventing a shorter string from being replaced first and corrupting a longer one.
- **Dynamic compute allocation**: logic judged simple by `is_complex_logic()` (such as `A==B`) skips the dictionary and is written to disk as-is;
  only complex causal chains are compressed via the dictionary (measured 39B→18B, 51B→18B, 102B→45B).
- **Lossless self-check** `memory_roundtrip_check()`: compress → decompress and compare byte by byte.
  All 8 boundary input groups pass: multiple occurrences, original text containing idiom literals, containing delimiter literals, simple logic, multiple dictionary hits.
- **The dictionary consists of genuine classical idioms**: `dict.txt` has 20 entries, each an idiom / classical phrase from a canonical text
  (一叶障目 "one leaf blocks the view," *Heguanzi*; 管中窥豹 "seeing a leopard through a tube," *Shishuo Xinyu*; 孤证不立 "a single piece of evidence does not establish," textual criticism; 三思而行 "think thrice before acting," *Analects*;
  本末倒置 "putting the cart before the horse," *Book of Rites*; 防微杜渐 "nipping problems in the bud," *Book of Later Han*; 薪火相传 "the torch is passed on," *Zhuangzi*; 举一反三 "infer the rest from one example," *Analects*;
  前车可鉴 "the overturned cart ahead is a warning," *Xunzi*; 釜底抽薪 "take the firewood from under the cauldron"; 洞若观火 "as clear as viewing fire," *Book of Documents*; 循名责实 "holding names to actualities," etc.),
  whose meanings genuinely correspond to modern causal strings (not forced vernacular four-character words). After compression the log reads like
  `因为「孤证不立」，所以导致「管中窥豹」` ("Because `「孤证不立」` — a single piece of evidence does not establish — therefore it leads to `「管中窥豹」` — seeing a leopard through a tube") — classical Chinese, human-readable, losslessly restorable.
- **Two-layer physical archiving** `memory_pack_logs(clean_after)`:
  - Layer 1, `.tar` **archive library**: `tar -cf` collects the shard logs and the error log into `session_archive.tar`,
    archiving only without compression; entries can be listed one by one with `tar -tf`.
  - Layer 2, `.xz` **compressed library**: `xz -k` compresses the archive library into `session_archive.tar.xz`,
    with `-k` retaining the `.tar` so both layers are visible at once. Measured 30720 B → 2068 B (xz compression ratio 93.3%).
  - By default the original shards are **not** deleted (warm memory stays searchable); `archive clean` clears old shards only after both layers succeed,
    and always retains `errors.log` for appending.
- **Sharding**: logs are automatically split every 64 KB into `session_000000.log` → `_000001` (`AIC_LOG_SHARD_CAP`).

Subcommands: `./aic_seed compress|decompress|roundtrip <text>`,
`./aic_seed archive [clean]`. The dictionary maintains protocol invariants: idioms are unique, and original strings contain no delimiters.

## Cold Memory Reload

Besides their body text, rule files store machine-readable fields (`rule_id / origin / active / verified / refuted / vartype / premise / conclusion / polarity`).
At startup the program first loads the built-in seed rules, then reloads solidified rules from `cold_repo/rules/`, so training accumulates across sessions.
`# vartype:文件|文件|任意|任意` stores variable type constraints by X/Y/Z/W slot, so type checking does not "forget" after reload.

A negated premise is written in the file as `# premise:!Y|按SSO认证|X`; a refuted rule leaves a trace with `# active: 0 / # refuted: n`,
and remains disabled on the next startup — refutation is persistent, not a temporary in-memory flag.

## Engine Rigor Upgrade (Second Round: Patching Methodological Holes)

The first round filled in the "capabilities" (can train, bootstrap, speak, compress). The second round targets methodological defects:
some things were not left undone; rather, the way they were done did not hold up. Each is fixed one by one and verified with a discriminating experiment.

### 1. Incomplete Matching → Complete Solution Enumeration

- Defect: the old `rule_bind_next` enumerated facts only for the first premise; all other premises were "fixed on the first hit" (`match_premise` took the first one).
  Once a later premise failed, it would not go back and try another candidate, so multi-premise rules **missed solutions** — what should have been derived was not derived, and silently.
- Fix: the fact index chosen for each premise is stored in `choice[]`, advanced layer by layer like an odometer, backing up to the previous layer when a layer is exhausted.
  All legal binding combinations in the truth-table sense can be enumerated.
- Companion change: variables expanded from `X/Y` to `X/Y/Z/W` (`AIC_BIND_CAP=4`), and the premise limit from 3 to 4.
  The old engine could not **express** three-hop four-variable rules at all; after expanding the variables, the matcher had to backtrack, so the two changes only make sense together.
- Discriminating experiment `C01_TRANSITIVE`: `二进制B` has two `依赖` ("depends-on") facts; the first one, `库L1`, has no `位于` ("located-at") fact.
  The rule `X|链接为|Y ∧ Y|依赖|Z ∧ Z|位于|W → X|最终落在|W` must abandon L1 and backtrack to L2 to hold.
  Result: the old binary says "not derived"; the new engine says "derived."

### 2. Silent Coexistence of Contradictions → Conflict Detection and Resolution

- Defect: `engine_fact_assert` only checked whether the same polarity already existed; positive and negative polarities could coexist and inference would proceed.
- Fix: check for the opposite polarity before writing; a hit is judged a genuine conflict. The resolution principle is that **external observation outranks internal inference** —
  inference products give way (the write is rejected with a trace), and external input overturns the old opposite-polarity fact.
  A conflict on the same conclusion is counted only once; otherwise every retry would turn the counter into noise.

### 3. Can Only Confirm, Cannot Falsify → Counterexample Evidence Decay

- Defect: `verified_count` only increased, never decreased. Once a rule was established it stayed established forever; knowledge only accumulated and was never weeded out.
  This is the missing half of the bootstrap loop — in Popper's sense, knowledge grows through falsification, not through accumulating confirmations.
- Fix: `REFUTE=<rule ID>` names a counterexample and decrements by `AIC_REFUTE_STEP=25`; when the count reaches ≤ 0, `active=0` is set automatically
  and the state is written back to cold memory; a decayed rule is no longer eligible to serve as a "guard" blocking other rules (`guard.c`).
- Discriminating experiment `C07→C10`: `R_SHORTCUT` (depends-on implies arrival, dropping the landing-point premise) first "happens to hold" on a favorable example,
  then two independent counterexamples decay it into disablement; when all three premises of `C10` are present, it must still not predict.
  The control group `S02_CONTROL` shows that without falsification it would predict the same thing. **Falsification truly changes behavior, not just bookkeeping.**

### 4. Induction Without Generalization → Cross-Case Minimal Generalization

- Defect: the old `induce_chains` merely attached r2's conclusion to r1's premise, and `abstract_from_error` hard-coded the conclusion predicate
  as "needs second verification." It could not learn new structures, only move things around and apply templates.
- Fix: the experience pool records "which case derived what and what the immediate cause was"; the same-predicate structures of two **different cases** undergo
  anti-unification — identical parts remain constants, differing parts become variables, and predicates must match (no forcing when structures are not isomorphic).
  The resulting analogical rule is only a candidate; it is promoted only after the third and fourth cases each confirm it.
- Discriminating experiment `G01→G04`: two all-constant special cases, `NVMe盘A|接在|插槽1 → 共享带宽` and
  `NVMe盘B|接在|插槽2 → 共享带宽`, generalize to `X|接在|Y → X|共享带宽|Y`;
  the third case, `NVMe盘C`, has no rule available and relies entirely on this **hypothesis** to predict and be confirmed; the fourth case promotes it.

### 5. Confirmation Bias → Tightened Confirmation Conditions

- Defect: candidate promotion only looked at "expected-conclusion pattern match," so running the same case twice could rack up two confirmations;
  and it did not check whether the rule's premises actually held in the fact base.
- Fix: confirmations are deduplicated by case (`confirm_case`), and before promotion `rule_has_support()` must genuinely trigger.
  An empty rule is discarded even if "confirmed."

### 6. Distinguishing Negation from "Not Knowing"

- Premises support the `!` prefix (`premise_polarity = -1`), so rules can express "unless."
- But **no default negation** is used: `!P` matches only facts explicitly judged false; "not recorded" is not treated as "not holding."
  Under an open-world assumption, absence is not falsity — `C04_UNLESS_BLOCKED` specifically verifies this.

### Still Unresolved (Honest List)

- Predicates have no argument type signatures (sort/type), so cross-domain isomorphism can still cause false matches. → Resolved in the third round; see the next section.
- Only forward chaining; no goal-driven backward proof or counterfactual explanation.
- Rule conflict resolution is ordered only by evidence count + degree of specialization, with no domain priority.
- The index layer is not implemented; inference is still O(rules × facts^premise count).

## Argument Type Signatures (Third Step: Giving Predicates Types)

The first hole left by the previous round was "predicates have no type signatures, so a cat and a file can be judged as sharing a source." This round patches it,
and does **types only**, introducing no similarity / scoring / probability — a type is a binary judgment, not a weight.

### 1. Type Lattice

`AicType`: `任意 > 实体 > {文件 > 源码, 进程 > 服务, 模块, 设备, 主机, 寄存器, 指令, 数值, 动物}` (any > entity > {file > source code, process > service, module, device, host, register, instruction, number, animal}).
Two subtype relations are meaningful: source code is a file, and a service is a process.

**Unknown is unguarded**: `TYPE_ANY` is compatible with any type. If a type cannot be guessed, it is allowed through — the same open-world discipline as "not recorded ≠ known false." So types take effect through **declaration**, not through "default deny."

### 2. Where Types Come From

- Lexical guessing: a name containing roots such as `文件/程序/服务/寄存器/插槽/猫/.c/.pyc` ("file / program / service / register / slot / cat / .c / .pyc") is assigned the corresponding type;
  extensions are decided by suffix (`.pyc` is not stolen by `.c`). More specific words are ordered ahead of more general ones.
- Explicit declaration: `DECL=汤姆:animal` in a training file overrides the guess. `DECL` opens the gate for the checker; it is not there to pick faults with the data.
- Predicate signatures: built-in axiomatic predicates are written in the signature table in `types.c`; in training files, `SIG=位于:file>host`
  can add a signature to any predicate, with subject type > object type; `*` means no restriction at that position.
- **Only give signatures to predicates whose argument roles are certain.** `依赖` / `同源` / `基于微架构` are overloaded across domains in the corpus
  (`依赖` can take both binaries and services), so a hard signature would wrongly kill legitimate facts — more signatures are not always better;
  one wrong signature invalidates one piece of knowledge.

### 3. Three Checks

| Layer | Location | Effect | Observable Consequence |
|---|---|---|---|
| Write layer | `engine_fact_assert` | Facts with arguments in the wrong position are not admitted | `type_rejects++`, trace left |
| Unification layer | `match_premise_at` | Variables carry type constraints; failure to bind means match failure | Rule does not fire, **no write trace** |
| Load layer | `engine_rule_typecheck` | A variable required to be both file and process → dead rule | `type_conflict=1`, statically judged dead |

Variable types are not hand-written; they are inferred from signatures: for each variable at each argument position in premises and conclusions,
the types required by the signature are merged at that position (narrowed on the lattice). So once a rule is loaded it knows
`X:进程 Y:文件 Z:文件 W:主机` (X: process, Y: file, Z: file, W: host), and can immediately detect a dead rule such as "the conclusion position requires a process while the premise has already restricted it to a file."
`type_conflict` is a **derived** property; it does not destroy the rule itself, and the rule can be revived by correcting the signature and recomputing.

### 4. Persistence

`.rule` files gain `# vartype:文件|文件|任意|任意` (by X/Y/Z/W slot). After cold-memory reload,
type constraints still apply; otherwise "reopening once makes it forget."

### 5. Training Set `type_training.txt` (8 Cases, All Consistent)

Each group is a control experiment that changes only one word:

- **T01/T02**: the same predicate `位于`, the same object `宿主机H`, with the subject changed from "library" (`库`) to "cat" (`猫`):
  legal triggers, illegal is rejected. Same predicate, same object; the only variable is the subject type.
- **T03/T04**: compile → link → produce. `T04` changes the subject to a cat: the fact itself is legal (the subject position of `编译为` is unrestricted),
  but `X` requires source code at the conclusion position `产出`, so unification fails when bound to the cat. `EXPECT_TYPERR=0` is key here:
  no fact is rejected at write time, proving the interception occurs at the unification stage rather than "derive first, then reject."
- **T05/T05B**: a cat and a file cannot share a source; with the object unchanged and the subject changed to a file, it immediately holds.
- **T06**: a variable is required to be both a file and a process: judged dead at load time; no need to wait for inference to run empty.
- **T07**: the name is not in the lexical dictionary and is pinned as an animal only via `DECL`. Delete that `DECL` line and the case immediately fails
  — the direct consequence of "unknown is unguarded," and the place where knowledge must be added to the type system.

### 6. Counter-Experiments (Remove the Check and See Whether It Really Blocks)

| Removed | Result | Explanation |
|---|---|---|
| Variable type check at the unification layer | `T04`'s type rejection changes from 0 to 1 | Conclusion unchanged, but the interception point slides from the unification layer to the write layer — the counter exposes this |
| Type gate at the write layer | `T02`/`T05`/`T07` fail | Illegal propositions really enter the memory store |

### Still Unresolved (Honest List for the Type System)

- No polymorphism / parameterized types: `同源`'s requirement that "both arguments must be of the same type" cannot be expressed; it can only be written as file × file.
- Signatures are hand-written knowledge and cannot be learned from data (what would be learned is only "the first observation defines it," exactly what we want to avoid).
- No unification of type variables; only merging on the lattice.
- Types do not affect conflict resolution or rule priority; they only govern admission.

## Real Kernel Harvesting (Step Five)

Target: `linux-7.3/` (Linux 7.3), 25 `.c` files each from fs/mm/kernel/drivers/net.
Tool: `aic_harvest` (`harvest.c`, a line scanner — no syntax tree, no semantic understanding).

**Evidence discipline**: a symbol has the form `kcalloc#4`, where `#` is a global ordinal corresponding to exactly one row in `evidence/harvest_index.tsv`
(path relative to the `--dir` source root + line number + function). basename is not used as identity — `fs/inode.c` and `fs/ext4/inode.c` share a name,
and mixing them up would be fabrication.

**C form → predicate**: `x = kmalloc()` → `分配出` (allocated); `if(!x)` / `WARN_ON(!x)` / `if((x=alloc())==NULL)` → `执行 非空检查` (perform a non-null check);
`x->f` / `x[i]` → `被 解引用` (dereferenced); `kfree(x)` → `释放` (free); `mutex_lock(&x)` → `加锁于` (locked at).

**Argument types come from syntax** (otherwise the type system is blind to real code): call site = operation, return value = pointer, function name = function,
`mutex_lock` argument = lock. `锁 ⊂ 指针` (lock ⊂ pointer) and `错误码 ⊂ 数值` (error code ⊂ number) are real subtype relations, so Y of `R_K_LOCK_PAIR` is merged into "lock."

**Four laws** (written to disk with signatures): `R_K_ALLOC_CHECK`, `R_K_LOCK_PAIR`, `R_K_FREE`, `R_K_MEM_SAFE` (the first three chain-compose into "can be safely dereferenced").

**Harvest result**: 125 files / 2614 functions / 43 allocation sites (43 checked, 0 unchecked) / 60 lock sites (58 paired, 2 with no unlock seen) / 27 free sites / 131 cases.

**Three interception lines**: 0 on real data (the harvester produces no dirty facts); 6/6 injected probes rejected; 810 bootstrap candidates judged dead by types (the inducer does not understand argument roles).

**Limitations**: function-level "has check" is an optimistic estimate; cross-function unlocks are invisible, so only "no unlock seen" is recorded, not asserted; lock sites are sampled at 60 (the index layer is not implemented);
path reachability is not judged. See `docs/KERNEL_HARVEST.md`.

## Design Constraints

- Pure C99, Linux, no third-party AI dependency; all intelligence arises from explicit symbols, rule inference, and causal error correction.
- Of the four memory layers, this stage implements hot memory (Arena), warm memory (sharded logs + classical-Chinese compression), and cold memory (Git); index memory is left for later.
- The external training interface must be a structured, traceable, documented text format, convenient for humans or programs to generate cases.

## Step Seven: Large-Scale Harvesting and the Index Layer

### 1. Expanding the Scope from 25 Files to 664

`fs/` contributes 500 `.c` files; `mm/` has only 164 `.c` files in total (500 were requested from each, but not enough were available — 164 is recorded truthfully). In total 664 files,
21110 functions, 509 allocation sites, 3466 lock sites, producing **4230 cases** and 1.1 MB of training text.

### 2. Three "Silent Distortions" Fixed First

| Defect | Consequence | Fix |
|---|---|---|
| `正向固化：` followed by an empty body | Cold memory holds a pile of rules nobody can understand | The persistence layer generates `「铭曰 / 白文」` ("inscription / vernacular") on the fly when the body is empty |
| Capacity limits (rules 192, facts 8192, symbols 4096) | Silent truncation past the limit; "training passed" becomes a lie | symbols 131072 / facts 65536 / rules 8192 / traces 65536 |
| Harvester allocation-site limit 1024 | On hitting the ceiling it simply `break`s; statistics are incomplete but "success" is still reported | Raised to 32768; on hitting the ceiling set `g_truncated` and warn |

### 3. Inscriptions: Persisted Rules Must Be Human-Readable

`nlg_rule_classic()` uses a classical-Chinese dictionary (70 predicate mappings) to rewrite rule triples into the `「凡…，则…」` ("whenever ..., then ...") sentence form.
Variables X/Y/Z/W are called in order `某/彼/此/它` ("certain / that / this / it"), with consistent reference within a single rule. Unlisted predicates are not force-translated;
they fall back to vernacular and are marked at the end with `〔此类谓词未雅译，姑以白文〕` ("this predicate has not been elegantly translated; vernacular is used for now") —
better to admit a failure to translate than to invent a semantically drifting phrase.

Example:

```
# rule_id: R_K_MEM_SAFE
正向固化：
铭曰：凡某具非空校验，某具无泄漏，则某可安全解引用。
白文：规则R_K_MEM_SAFE指出：若【某物满足非空校验】，且【某物满足无泄漏】，则【某物可以安全解引用】。
```

Both texts share the same triple, so it is impossible for "the inscription to say one thing while the rule does another."

### 4. The Index Layer: Four Tables, Zero Weights

The original engine scanned every premise layer from `facts[0]` to `facts[n-1]`, and re-scanned all rules for every conclusion derived.
With 16,700 facts, full training could not finish in ten minutes. The four things added are all merely "directories":

1. Predicate → fact vector (`IdxVec`, ascending, binary search to locate the continuation point)
2. (predicate, subject) → fact hash (compressing the 509×509 Cartesian product into 509×1)
3. Conclusion hash (reduces checking "conclusion already exists" from O(facts) to approximately O(1))
4. Dependency tracking + incremental enumeration: after a rule saturates, only new facts whose "predicate appears in that rule's premises" trigger recomputation;
   during recomputation each layer scans the new facts once (`start = base` when `p == layer`), without rerunning the full solution

Two additional fixes not involving indexes: a cache for fact type determination (an unchanged signature means an unchanged result),
symbol-table hashing (linear intern with over ten thousand symbols is O(n²)), and chain induction pairing only newly added traces
(originally each case paired the entire trace pairwise, which alone took 54 seconds).

> The index only answers "who might match"; whether it actually matches is still decided by the unification and type checks in `match_premise_at`.
> Zero mismatches across nine case suites is evidence that the logic did not change.

### 5. Measurements (Same Machine, Same 1000-Case Data)

| | Old path (`AIC_LEGACY=1`) | New path | Speedup |
|---|---|---|---|
| Training-section time | 39.94 s | 0.07 s | 570× |
| Unification attempts | 8,768,068,918 | 1,759,122 | 4985× |
| Fact scans | 10,407,443,928 | 1,062,704 | 9796× |

Full 4230-case run: **2.53 seconds** (including process startup, 58 MB struct calloc, and disk writes). The old path timed out at 600 seconds and did not finish at this scale.

### 6. Four Numbers from This Round

- **Errors blocked by types: 0.** The harvester outputs reduced triples (`操作|分配出|指针`) whose argument roles are naturally correct.
  The checks are live (6/6 injected probes rejected); the real kernel simply has no dirty data here.
- **1 rule judged dead at the load layer**: `R_MOUNT`'s signature is self-contradictory (the same variable is required to be both a file and a process).
- **Type exposure surface**: of 16735 facts, 4941 have an unknown object type (mostly conceptual nouns such as "non-null check" and "no leak"),
  all allowed through under "unknown is unguarded." This is the price of the open world and must be reported.
- **Laws: still 4**, but with 4306 practical activations (`LOCK_PAIR` 3398 / `ALLOC_CHECK` 443 / `FREE` 254 / `MEM_SAFE` 211).
  The rule count did not soar into the thousands because the 4230 real sites are highly isomorphic and reduce to 4 laws — more valuable than four thousand overfitted rules.

## Step Eight: Convergence Loop and Instruction-Level Inference

### 1. Convergence Condition: Threshold N=100

The problem is not "wrong rules" but "endlessly growing rules": bootstrap chains re-derive already-settled laws over and over,
treating each constant change as a new discovery. After the rule base grew from 82 to 88, the regression baseline was no longer fixed,
and "how many more rules this round has than last" became noise.

`AIC_CONVERGENCE_THRESHOLD 100` means: **once a law has run successfully on real cases 100 times,
it is taken as authoritative, and candidates duplicating it are no longer accepted.** Duplicate detection has two levels:

| Criterion | Condition | What It Blocks |
|---|---|---|
| Isomorphism (`rule_isomorphic`) | Predicates identical position by position, the same equivalence-class partition of variables, only constants differing | The same law re-derived with changed constants |
| θ-subsumption (`rule_subsumes`) | There exists a substitution θ such that all premises of the existing law fall within the candidate's premises and conclusions are position-wise equal | Specific instances when an existing law is more general |

The direction must not be reversed: only candidates for which "the existing law is more general or equivalent" are blocked. If a candidate is more specific than the existing law,
one-way unification necessarily fails, so it is allowed through — that is genuine specialization, not redundancy.

**Only candidates are blocked, not teaching.** Rules explicitly taught in are always accepted; human-provided knowledge should not be kept out by statistics.

Measurements:

- 4230-case kernel set: **0 blocked**. The reason is not that the criteria failed, but that all those candidates died at type checking
  (`变量X`'s conclusion position requires a pointer while its premise is already restricted to an operation), so they never reached convergence judgment.
- `convergence_probe.txt` (regression fixture, memory-only): after one law was empirically confirmed 121 times,
  an isomorphic instance minimally generalized from two cases was blocked, with per-entry log evidence:

  ```
  [归纳] 由 CV_DUP_A 与 CV_DUP_B 最小一般化出模式
  [收敛] 拒绝候选 BOOT_GEN_0_1_CV_DUP_B：被既有法则蕴含： R_CV_LAW（实证 121 次 ≥ 阈值 100），再派生不增信息
  ```

- **A/B comparison** (same probe data; the only variable is the threshold):

  | Threshold | Candidate admitted? | Rule count | Mismatched judgments |
  |---|---|---|---|
  | 1,000,000 (equivalent to switching off) | Admitted | 97 | 0 |
  | 100 (effective) | Rejected, with per-entry log evidence | 96 | 0 |

  `AIC_CONVERGE_N` changes only the threshold, not any inference path — mismatched judgments are 0 in both cases,
  and only the rule-base size changes. This is precisely evidence that "convergence governs only the knowledge boundary and does not touch judgments."
- After convergence the rule base stabilizes at 97 rules (90 + 7 ABI axioms); two consecutive `train_all.sh` runs
  produce byte-for-byte identical rule sets, so the baseline can be fixed. Note: this figure holds when starting with this repository's cold-store
  history; training from scratch with an empty cold store grows 2 additional intermediate ABI laws from the same cases
  (`BOOT_CHAIN_2_ABI_CS_CLOBBER`, `..._STACK_UNBAL`), with judgment results unchanged.

### 2. Instruction-Level Inference: Writing the ABI as Axioms

`aic_seed audit <file.s>` is the new external interface and the first time the engine is applied to "code" rather than "knowledge."

The division of labor must be stated clearly, otherwise it is self-deception:

- **`asm_probe.c` only does bookkeeping.** How much rsp increases or decreases (`push`/`pop`/`sub`/`add`/`leave`),
  which callee-saved register was written, and whether the stack top was aligned at a given `call` — all arithmetic, not judgment.
- **All judgment comes from rules.** The seven ABI axioms are written in `asm_abi_training.txt`,
  and inferred step by step by the engine: overwrite + not pushed → clobbered → violates System V → has a fatal defect.
  Delete `cold_repo/rules/R_ABI_*.rule` and it can only do bookkeeping, unable to state a single conclusion.

Bookkeeping convention (relative to "the rsp at the moment of entering the function," recorded as 0):

```
pushq %r        off -= 8            leave     off = (movq %rsp,%rbp 时的 off) + 8
popq  %r        off += 8            返回时 off != 0 即栈未复原
subq $N,%rsp    off -= N            call 对齐判据：(off - 8) % 16 == 0
```

Three ailments, three verdict passages (every entry under `samples/` comes from real `gcc -O0` output with only one change):

| Sample | Mechanical Observation | Inference Chain | Verdict |
|---|---|---|---|
| `bug_stack.s` | rsp = -8 at return | stack balance (false) → stack not restored → violation → fatal | raises the stack without knowing how to close it, leaving 8 bytes on the stack at return |
| `bug_clobber.s` | rbx overwritten, not pushed | overwrite + not pushed → rbx clobbered → violation → fatal | overwrites the old value of rbx without first saving it |
| `bug_align.s` | rsp not 16-byte aligned at `call` | misaligned at the call site → violation → fatal | the stack was not aligned to sixteen bytes when calling out |
| `ok_accum.s` | balanced stack, no overwrite | no rule fires | no violation of the System V convention — acceptable |

The last one is the key counter-evidence: if the system only "judged everything fatal," that would not be analysis but a short circuit.
All four samples' judgments match expectations and have been folded into `train_all.sh` as regression tests.

### 3. Classical-Chinese Archiving

Case files land in `cold_repo/asm_cases/<sample>.txt` and contain four sections: `【观察】` (observation), `【推演】` (inference), `【判曰】` (verdict), and `【铭曰】` (inscription).
The inscription is generated by `nlg_rule_classic` from the same rule's triple and shares one set of facts with the inference chain,
so it is impossible for "the inscription to say one thing while the rule judges another":

```
【推演】
  R_ABI_CS_CLOBBER
      据 weighted|覆写|rbx
      据 weighted|入栈|rbx（已知不成立）
    => 推出 weighted|破坏|rbx
【判曰】
  覆 rbx 之旧而未先存其值。凡此皆戾于 System V 之约，故判为致命之疾。
【铭曰】
  凡某违SystemVABI之约，则某有致命缺陷。
```

`「已知不成立」` ("known not to hold") is the key at this layer: the function's not saving rbx is not "unknown" but "known false,"
so it is recorded as a negative-polarity fact and precisely matched by the rule's negated premise — still a binary judgment, with no probability.

### 4. Boundaries of This Round

- Bookkeeping recognizes only explicit instructions at the `p->` level; it does not track cross-function calls or register aliases
  (writing `%ebx` changes `%rbx`, but this file records the 64-bit name, so 32-bit spellings are missed).
- Only three categories are covered: stack balance, callee-saved registers, and call-site alignment. The ABI constraints on floating-point/vector registers
  (all xmm registers are caller-saved) are not implemented.
- Compiler-generated code does not make these three kinds of mistakes; they are really made when humans write assembly, hand-edit inline assembly,
  or write `naked` functions.
