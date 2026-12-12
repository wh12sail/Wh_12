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

<img src="docs/logo.png" width="96" align="right" alt="CausalNode">

# CausalNode

A rule-based inference kernel written in C. **It does not rely on weights—it relies on rules**: a conclusion holds only when its premises hold; if even one premise is missing, it says nothing.

Rules are learned from real source code and assembly. Every rule learned is stored in a self-versioned cold memory repository, traceable back to its origin and able to explain in one sentence "why you should say that". Archives are written in classical Chinese.

A work in progress, but it genuinely runs.

---

## Status

Versioning: This alpha release is versioned 0.01.0 for build-tool compatibility. The project's intended version is 0.01, in homage to the early Linux kernel versioning. 0.01.0 and 0.01 refer to the same release.

- `sh build.sh` compiles and runs the built-in demo with a single command, with no third-party dependencies
- **13 regression suites, 4,733 decision cases, all with 0 mismatches**, of which 4,230 come from Linux 7.3 and 248 from Firefox 145 C++ source code
- The rule base has **97 rules**, locked in `cold_repo/rules/`, each with a source and a support count. Running training adds more—the number learned varies slightly depending on the starting point (whether the cold repository has history), which shows it is genuinely learning, not a fixed table.
- Instruction-level auditing is available: feed it a piece of x86-64 assembly and it points out stack imbalance, callee-saved registers overwritten before being saved, and call sites not aligned to 16 bytes

<img src="docs/screens/01_train_all_pass.png" width="880" alt="Full regression output">

## What It Is Not

This section matters more than the one above.

- **Not a large model.** No weights, no vector retrieval, no probabilistic scoring. For the same input, the final verdict is identical every time (exploratory branches use true randomness from `/dev/urandom`, but it does not participate in decisions).
- **Does not learn from natural language on its own.** Rules come from structured cases fed by humans. It will not read an article and then "enlighten itself"—that is not within its current capabilities.
- **Not a general-purpose Q&A system.** It only answers what is in the rule base; if something is not there, it says so explicitly and does not make things up.
- **No perception layer.** It does not read images, read speech, or handle conversations.

## How It Works

**1. Facts are binary.** A fact is written as `主体|谓词|客体`, with a polarity: `+1` means known to hold, `-1` means known not to hold. If it is not recorded, it is unknown—no guessing, and no probability assigned.

**2. Rules are syllogistic.** Several premises entail one conclusion; variables are placeholders `X/Y/Z/W`, and `*` is a wildcard. Premises can be negative: `!X|入栈|Y` means "X is known not to have been pushed onto the stack"—this is not "unknown", it is known to be false.

**3. Type gating comes before inference.** Each predicate declares argument types, and rules are statically checked at load time: rules with type mismatches are killed outright and never enter inference. This layer blocks more errors than the inference layer does.

**4. Conflict resolution protects meta-rules.** When two rules point to opposite conclusions, it first checks which one is more specific and which one has empirical support; meta-rules (rules that record "how to reason") are protected and may not be overturned by ordinary rules.

**5. Learned rules go into the cold memory repository.** `cold_repo/` is itself a git repository: each major law is committed once, and error corrections get an `error_*` tag. You can look up which rule was learned when, from which case, and by whom it was overturned. Git does not accept nested repositories, so the whole repository is packaged as `cold_repo.tar.xz` and shipped with the source; the first run unpacks it automatically. An existing cold repository is never overwritten. Hot memory lives in the process; cold memory lives on disk and is reloaded on restart.

**6. A convergence loop prevents bootstrap bloat.** If a new candidate is **isomorphic** to an existing law, or is **θ-subsumed** by an existing law (there exists a substitution such that all of the former's premises fall within the latter's premises and the conclusions are identical), it is rejected from the repository—deriving it adds no information. The threshold is 100 empirical instances, and environment variables can be used for A/B testing.

## Quick Start

```bash
git clone <repo> && cd <repo>
sh build.sh          # compile + run the built-in demo
sh train_all.sh      # 13 regression suites, about a minute or two
```

You need `gcc`, POSIX `sh`, and `tar` + `xz` (to restore the cold repository from the archive on first run). `git` is optional—if installed, learned laws have version history; if not, inference still runs, just without versioning.

## Commands

| Command | Effect |
|---|---|
| `./aic_seed` | Built-in demo: the full flow from feeding facts to rule solidification |
| `./aic_seed train <文件>` | Train from a case file (`-` means read from standard input) |
| `./aic_seed say <主体\|谓词\|客体> [...]` | Feed a fact and have it explain its reasoning in natural language |
| `./aic_seed explain <主体\|谓词\|客体>` | Explain "why this conclusion can be drawn" |
| `./aic_seed report` | Have it report what it knows |
| `./aic_seed audit <汇编.s> [卷宗目录]` | Instruction-level inference: register bookkeeping → rule inference → verdict |
| `./aic_seed compress <文本>` | Classical-Chinese compression: complex causality → idiom slots |
| `./aic_seed decompress <文本>` | Decompress on demand, restoring the original causal chain |
| `./aic_seed roundtrip <文本>` | Lossless self-check: compress then decompress, compare byte by byte |
| `./aic_seed archive [clean]` | Two-tier archiving: a `.tar` archive repository + a `.xz` compressed repository |

For the case format, see the comments at the top of `train.c` and [docs/en/SPEC.md](docs/en/SPEC.md); for examples, see `train_cases.example.txt`.

## Directory Layout

```
.
├── aic.h              Public types and constants
├── main.c             Command-line entry point
├── engine.c           Inference engine: unification, type gating, conflict resolution, convergence criteria
├── types.c            Type system and predicate signatures
├── memory.c           Hot memory: symbols, facts, rules, traces
├── git_store.c        Cold memory: rule persistence and version control
├── nlg.c              Natural language layer: classical-Chinese inscriptions + vernacular text
├── train.c            Case trainer
├── guard.c            Self-destruction guard
├── arena.c            Object pool
├── asm_probe.c        Instruction-level auditing: register bookkeeping, judgment left to the rules
├── harvest.c          Harvester: kernel C source, plus C++ source under --cpp (standalone binary)
├── cold_repo.tar.xz   Cold repository archive: rules + full git history, unpacked on first run
├── cold_repo/rules/   Unpacked rule base (runtime data, not tracked), each with premises/conclusion/source/support
├── samples/           Four real assembly samples: one correct, three each with one fatal flaw
├── *_training.txt     Training cases: ISA, compilation, assembly, kernel, Firefox C++, multilingual, types, rigor, ABI
├── docs/              Specs, kernel harvesting reports, instruction audit volume one, screenshots
├── build.sh           One-command build + demo
└── train_all.sh       Full regression
```

## Known Limitations

Written here so that those who come later do not have to run into these themselves.

- **Covers only two kinds of "visible" things**: the structure of C source code (alloc/free, lock pairing, non-null checks) and the stack and registers of x86-64 assembly. It is not a static analyzer and does not perform interprocedural analysis.
- **Auditing only recognizes 64-bit register names in AT&T syntax** and covers only three classes of flaws (stack imbalance, callee-saved registers overwritten before being saved, misaligned call sites). Calls across functions and `xmm` registers are not tracked. Unusual code may yield missed detections—a missed detection is not a misjudgment.
- **All judgments come from rules, not hardcoding.** Delete `cold_repo/rules/R_ABI_*.rule` and the auditor will only do bookkeeping, no condemning. This is a feature, and also the reason it can be verified.
- **The convergence threshold of 100 is an empirical value.** It is not a derived optimum.
- **The classical-Chinese layer is template-generated, not authored.** It guarantees reproducible wording and a word-for-word path back to the rule triples, but does not guarantee literary flair.

## License

GPLv3; see `LICENSE` for the full text.

## Contact

- Email: wh_12_sail@outlook.com
- QQ group: 784968803

One person cannot finish this; several can. If something is missing or a judgment is wrong, feel free to open an issue directly.
