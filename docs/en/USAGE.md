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

# Usage Manual

For people who mean "I actually want to get something done with it." For the specification and design rationale, see [SPEC.md](SPEC.md); this document only covers how to use it.

---

## 0. Prerequisites

```bash
gcc --version      # requires gcc
git --version      # optional: cold memory version history is available only if installed
```

These are the only two external dependencies. No pip, npm, or cmake.

```bash
cd <repository directory>
sh build.sh        # compile, and run the built-in demo once
```

`build.sh` does not need execute permission (invoke it with `sh`), and it will not touch your system directories.

---

## 1. Teach It the First Rule

Case files are plain text, with `key=value`, separated by blank lines or `CASE=`, and lines starting with `#` as comments. A minimal usable case:

```
CASE=P001
TYPE=positive
DECL=文件A:file
DECL=文件B:file
SIG=同源:file>file
FACT=文件A|哈希一致|文件B
FACT=文件A|实体一致|文件B
EXPECT=文件A|同源|文件B
INFER=1
RULE_PREMISE=X|哈希一致|Y
RULE_PREMISE=X|实体一致|Y
RULE_CONCLUSION=X|同源|Y
```

```bash
./aic_seed train my_cases.txt
```

Look for three things in the output:

- `案例=N 判定不符=0` — everything is judged as expected
- `规则=N(生效M)` — the total number of rules and how many of them were not killed by the gate
- `错误案例=` / `冲突=` — the number of reverse corrections and rule conflicts

`判定不符` does not mean "the program crashed"; it means **its judgment disagrees with your expectation**. What you should look at at this point is not the code, but that rule: either you taught it wrong, or there is a more general law in the rule base overriding it.

For the full field table (`TYPE`, `FACT`, `INFER`, `FIX_RULE`, `RULE_POLARITY`, `REFUTE`, `GENERALIZE`, etc.), see the comment at the top of `train.c`; for examples, see `train_cases.example.txt`.

---

## 2. Teach It an Entirely New Domain

Follow the order exactly; do not skip steps:

1. **Declare types and predicate signatures**. `DECL=猫:animal`, `SIG=位于:file>host`. Type names may be written in Chinese.
2. **First provide positive cases** (`TYPE=positive`) to let it establish the rules.
3. **Then provide negative cases** (`TYPE=negative`), using `FIX_RULE=` to specify the correction rule to be solidified, so that it knows "reasoning this way is wrong."
4. **Finally run a full regression once**: `sh train_all.sh`, to confirm the new domain has not overturned any old judgments.

The four fields `REASON/FLAW/FIX/CHAIN` of a negative case are mandatory. They are not notes meant merely for human readers — when solidified, they are written into cold memory and become evidence of "why this rule exists."

It is recommended to put the new domain in a separate file and add a line `run my_cases.txt` to `train_all.sh`, so that every future regression includes it.

---

## 3. Ask It Directly

```bash
./aic_seed say "文件A|哈希一致|文件B"
```

Feed it facts, and it will print whatever conclusions it can derive together with the reasoning chain. When it cannot derive anything, it will say explicitly "暂未触发新结论，种子保持沉默" — that is by design, not a malfunction.

```bash
./aic_seed explain "文件A|同源|文件B"
```

Reverse lookup: on what grounds does this conclusion hold, and which rules and which facts were used.

```bash
./aic_seed report
```

Have it report what it knows: symbols, facts, rules, error cases, and the number of gate rejections.

---

## 4. Audit an Assembly Snippet

```bash
# first try the four bundled samples (one correct, three each with one fatal flaw)
sh asm_audit.sh samples/bug_stack.s
sh asm_audit.sh samples/ok_accum.s

# to audit your own: generate assembly from C, then hand it over
gcc -O0 -S your.c -o your.s
sh asm_audit.sh your.s

# multiple files at once; if the last argument is an existing directory, it is used as the dossier output location
sh asm_audit.sh a.s b.s c.s /tmp/cases
```

The verdict is written to `cold_repo/asm_cases/<filename>.s.txt` (or the directory you specify).

**It does not compile, disassemble, or execute your code.** It only does register bookkeeping (relative to `rsp=0` on function entry: `pushq -8`, `popq +8`, `subq $N -N`, `call` alignment criterion `(off-8)%16==0`), and then reasons by means of `cold_repo/rules/R_ABI_*.rule`. Therefore:

- Delete those rules and it will only do bookkeeping, without issuing verdicts — the judgment really comes from the rules, not from hardcoding
- If the first run reports "ABI axiom not in cold memory", it will automatically teach itself once using `asm_abi_training.txt`; this is idempotent and will not write two copies

For coverage and the boundaries of missed detections, see [ASM_AUDIT.md](ASM_AUDIT.md).

---

## 5. Managing Cold Memory

`cold_repo/` is an independent git repository carrying the rule base and its full commit history. Git does not accept nested repositories (the outer one records only a gitlink, so a clone gets an empty directory), so the whole repository is packaged as `cold_repo.tar.xz` alongside the source. On startup the program follows three gates:

1. `cold_repo/` already exists → mount it as-is, **never overwrite** (even if it is empty or you have modified it)
2. No directory but `cold_repo.tar.xz` is present → unpack and restore automatically
3. Neither exists → initialize an empty repository

So the first run after cloning restores the cold repository from `cold_repo.tar.xz`, and the rules and commit history come back together.

```bash
git -C cold_repo log --oneline | head    # which laws have been learned, in reverse chronological order
git -C cold_repo tag                     # error_* tags = recorded points of error corrections
git -C cold_repo show HEAD~3:rules/X.rule # what a certain rule looked like three versions ago
```

Each `.rule` file carries structured fields (`# premise:` / `# conclusion:` / `# vartype:` / `# support:`) readable by both humans and machines, and is loaded back verbatim on restart.

**To start from scratch**: simply delete the files under `cold_repo/rules/` other than the seed files; the seed rules are hardcoded in `engine_load_seed_rules` and cannot be deleted. Before deleting, take a look with `git -C cold_repo log` — do not casually throw away something that took a long time to learn.

**Do not delete the whole `cold_repo/` directory**: on the next start the program will find `cold_repo.tar.xz` and restore the packaged rules and history verbatim, so nothing was really cleared. To reset, empty the rule files inside the directory and keep the directory itself.

---

## 6. A/B Testing and Stress Testing

| Variable | Effect | Typical usage |
|---|---|---|
| `AIC_NO_GIT=1` | infer only, do not write to disk | `AIC_NO_GIT=1 ./aic_seed train big.txt` measures engine speed without being slowed down by disk I/O |
| `AIC_CONVERGE_N=<N>` | override the convergence threshold (default 100) | `AIC_CONVERGE_N=1000000` disables convergence, to see which additional rules appear once it is lifted |
| `AIC_LEGACY=1` | take the legacy inference path | for comparison, to confirm the new path has not changed the conclusions |

The correct way to read A/B results: **with the threshold disabled, the number of rules increases while the judgments remain unchanged** — this shows that convergence only moves the knowledge boundary, not the judgment. If the judgments change as well, then some case depended on a candidate that should have been converged away, and it needs to be re-examined.

---

## 7. Troubleshooting

| Symptom | Cause | Remedy |
|---|---|---|
| `判定不符=N` | the rule base disagrees with the expectation | check whether the case's `EXPECT` is covered by a more general rule; use `explain` to trace the basis |
| `规则=N(生效M)`, with M much smaller than N | many rules are killed by the type gate | check whether `DECL`/`SIG` are missing; when a type is missing, the predicate degrades to `*` and the rule is statically rejected |
| the audit reports "insufficient observation" and no verdict | bookkeeping broke off halfway | only AT&T 64-bit register names are recognized; check whether 32-bit names or Intel syntax were used |
| `[Git] ...` with no new commit afterwards | `git` is not installed, or the cold repo has no identity | install `git`; the program will add a repository-local identity; if it still fails, manually set `git -C cold_repo config user.email` |
| `收敛：拦截同构候选=0` | not enough candidates, or the threshold was raised | normal. The assertion in the regression requires ≥1 and uses a specially constructed probe file |
| after running, `git status` shows the rule files changed | the run refreshes the `support` / `origin` fields of rules | normal. Rules are learned state, not read-only configuration. Artifacts and logs are excluded by `.gitignore` |

---

## 8. Cleanup

```bash
rm -f aic_seed aic_harvest data/*.log     # artifacts and run logs
rm -rf cold_repo/asm_cases                # audit dossiers
rm -rf cold_repo/.git                     # also clear the cold memory version history (irreversible)
```

The rules in `cold_repo/rules/` will not be deleted by the commands above — that is its knowledge, and deleting it means having to teach it again.

Deleting the entire `cold_repo/` directory will not really clear it either: the next start detects `cold_repo.tar.xz` and unpacks the rules and history as they were at packaging time. This is a safety net, not a bug — an accidental deletion can be recovered.

---

## 9. Harvesting Cases from C++ Source (Firefox 145)

Harvesting by default recognizes only Linux kernel symbols: `kmalloc` / `kfree` / `mutex_lock`. `--cpp` enables C++ mode: directory walks include `.cc` / `.cpp` / `.cxx`, and the harvester recognizes `new`, `MakeUnique`, and `moz_xmalloc` allocations, `delete` releases, and `MutexAutoLock` RAII pairing.

```bash
./aic_harvest --cpp --dir <source-root>/xpcom --dir <source-root>/mfbt \
              --max-files 400 --max-lock 200 \
              -o firefox_cpp_training.txt -i evidence/firefox_index.tsv
./aic_seed train firefox_cpp_training.txt
```

Two rules worth not cutting corners on:

- `new` and `MakeUnique` throw on failure and **do not return null**, so they are excluded from the "check after allocation" rule. They are still recorded as evidence and take part in release pairing. `malloc` / `moz_xmalloc` / `PR_Malloc`, which can return null, participate in null-check teaching as usual. Teaching the former as the latter would teach a false rule.
- `MutexAutoLock guard(mtx)` unlocks automatically when it goes out of scope, so the harvester treats the last line of the function as the unlock point. Such sites are all positive pairing cases; there is no "locked but forgot to unlock" negative case.

Evidence records only paths relative to the `--dir` source root. When a single file is passed without `--dir`, only the file name is recorded — never a host absolute path.
