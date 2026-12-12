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

# Real Kernel Harvest Report (Step Five)

Target: `linux-7.3/` (Linux 7.3 "Baby Opossum Posse")
Scale: five top-level directories fs / mm / kernel / drivers / net, taking 25 `.c` files from each, for **125 files and 2614 functions**
Output: `kernel_harvest_training.txt` (1264 lines, 131 cases), `evidence/harvest_index.tsv` (132 lines of evidence), `aic_harvest` (860 lines of C)

---

## 0. First, correcting a premise

**There was originally no `kernel_harvester` in this project.** `grep -r harvest` returned zero hits across the whole tree; the 18 "kernel axioms" in the second round were copied by hand from `init/main.c` and `Makefile`, not extracted by a program.

So the first thing to do this round was to build it: `harvest.c` → `aic_harvest`. It is a line scanner — no syntax tree, no semantic understanding — and recognizes only the few C forms it can prove. **If it cannot recognize something, it discards it**; it does not guess.

## 1. Evidence chain: one fact, one serial number

Symbols take the form `kcalloc#4`, where the number after `#` is a global serial corresponding to exactly one row in `evidence/harvest_index.tsv`: a path relative to the source root + line number + enclosing function.

```
4  alloc  kcalloc#4  .../fs/omfs/inode.c  351  omfs_get_imap  has non-NULL check
14 lock   d_lock#14  .../fs/dcache.c     1048  d_make_discardable  no unlock seen within the same function
```

**Why file names are not used as identity**: `fs/inode.c`, `fs/ext4/inode.c`, and `fs/xfs/inode.c` are all named `inode.c`. Using the basename as a symbol would merge evidence from three different sites into one — that would be fabrication. The serial number guarantees "one fact, one site".

## 2. C forms → predicates → types

| Source form | Fact | Argument type (from syntax, not from word meaning) |
|---|---|---|
| `char *buf = kmalloc(...)` | `kmalloc#7 allocates buf#7` | call site=operation, return value=pointer |
| `if (!buf)` / `if (WARN_ON(!buf))` / `if ((buf = kzalloc(...)) == NULL)` | `kmalloc#7 performs non-NULL check` | operation |
| `buf->f` / `buf[i]` | `buf#7 is dereferenced` | pointer |
| `out: kfree(buf)` | `kfree#7 frees buf#7` | operation / pointer |
| `mutex_lock(&sbi->lock)` | `mutex_lock#9 locks sbi_lock#9` | operation / lock |

The two subtype relations `lock ⊂ pointer` and `error-code ⊂ number` are real: in C a lock is a handle/address. Therefore Y of `R_K_LOCK_PAIR` is merged on the lattice into **lock** (premise requires a lock, conclusion requires a pointer → take the narrower one), rather than a generic pointer.

## 3. Harvest results

| Item | Count |
|---|---|
| Files / functions | 125 / 2614 |
| Allocation sites | 43 (**43 with non-NULL checks, 0 without**) |
| Lock sites | 60 (58 paired, 2 with no unlock seen in the same function) |
| Free sites | 27 |
| Training cases | 131 |
| Overlong functions skipped | 0 |

**The allocation item has zero dirty data.** The Linux source is extremely disciplined on this law (`checkpatch` watches it too); I scanned 43 sites and not one lacked a check. This zero is a genuine conclusion, not something I cherry-picked.

## 4. Four laws distilled

| Rule | Premise | Conclusion | Variable types | Real support |
|---|---|---|---|---|
| `R_K_ALLOC_CHECK` | `X allocates Y` ∧ `X performs non-NULL check` | `Y satisfies non-NULL validation` | X:operation Y:pointer | 43/43, 0 counterexamples |
| `R_K_LOCK_PAIR` | `X locks Y` ∧ `Z unlocks Y` | `Y satisfies pairing` | X:operation Y:**lock** Z:operation | 58 paired; 2 with insufficient evidence |
| `R_K_FREE` | `X allocates Y` ∧ `Z frees Y` | `Y satisfies no-leak` | X:operation Y:pointer Z:operation | 27 |
| `R_K_MEM_SAFE` | `X satisfies non-NULL validation` ∧ `X satisfies no-leak` | `X can be safely dereferenced` | X:pointer | chained from the previous two |

`R_K_MEM_SAFE` was not read directly from the data; it was **inferred**: given three things at a site — "allocated + non-NULL check performed + freed" — the engine walked its way to `safe dereference` in three steps on its own. This is currently the hardest-core rule, and the object of this archive.

## 5. Interception statistics (three lines, counted separately)

| Line | Count | Notes |
|---|---|---|
| Type rejections on real data | **0** | The harvester assigns types by syntactic form and produces no dirty facts itself; this is a good thing, not a failed check |
| Injected probes | **6/6 rejected** | animal→operation, function name→operation, pointer→operation, lock→operation, pointer→lock; the 7th, a legal fact, was reasoned about normally |
| Bootstrap candidates killed by type | **810** | The inducer only concatenates triples and does not understand argument roles; these candidates would have gone straight into cold memory before step three |
| Gate (premise conflict) interceptions | 0 | No rules with "same premise, opposite conclusion" exist in the real data; recorded as 0 honestly |

The six reasons from the injected probes (verbatim program output):

```
The subject of predicate "allocates" requires an operation, but "Tom" is an animal
The subject of predicate "allocates" requires an operation, but "kmalloc" is a function
The subject of predicate "performs" requires an operation, but "bare pointer" is a pointer
The subject of predicate "locks" requires an operation, but "kmalloc" is a function
The subject of predicate "locks" requires an operation, but "suspicious lock" is a lock
The subject of predicate "locks" requires an operation, but "bare pointer" is a pointer
```

Counterexample probe `kernel_probe_refute.txt`: deliberately loads an over-generalized "locking implies pairing" rule and takes a cut at two real sites (`dcache.c:1048`, `dcache.c:2971`): `remaining evidence 100→25→0, rule deactivated`, and from the fourth constructed site onward it no longer predicts. **These two sites are not "violating code" but "insufficient evidence"** — the unlock may be in `finish_dput()`, invisible to a line scanner. They suffice only to refute that over-generalization, not to assert that the kernel has a deadlock.

## 6. Three pitfalls the harvester itself fell into (all at the "fabricating facts" level)

1. `char *buf, *p = ERR_PTR(-ENOMEM);` — the `*buf` in a declaration was treated as a dereference. A line scanner cannot reliably distinguish declarations from dereferences, **so `*p` is never counted as a dereference; only `p->` and `p[` are recognized**. Better to under-harvest.
2. `sbi->s_imap = kcalloc(...)` — the lvalue was truncated to `imap`, so `if (!sbi->s_imap)` could never be found and good code was judged a dirty fragment. Changed to support `a->b` member chains.
3. `if ((skb = alloc_skb(...)) == NULL)` — the check is written inside the assignment expression, the most common idiom in the kernel. Criterion: the statement starts with `if` and parentheses are still unclosed up to the assignment operator.

In all three cases "dirty data" was reported first, then the source was checked manually, revealing that the harvester was wrong and the code was not. **Every zero in this report was verified this way.**

## 7. Limitations (stated clearly, without ambiguity)

- **"Has a check" is optimistic**: function-level scanning; it does not look at position or branch reachability. A check written after the dereference still counts as "has". Therefore "0 unchecked" is credible (no check appears anywhere in the function), while "checked" may be inflated.
- **Invisible across functions**: if the unlock/free is in a callee, the line scanner always records "no unlock seen" and makes no assertion.
- **Lock sites sampled at 60**: the indexing layer was not implemented (you asked to wait until the kernel is fed in before adding a hash index), and the full 661 sites would degrade inference to O(n²). Sampling follows file traversal order, not random.
- **No path-reachability judgment**: it only judges "whether this operation exists within the same function", not each return path.
- **All 810 bootstrap candidates dying** shows the inducer itself needs fixing: it does not look at argument roles when concatenating chains. The type system blocked them, but being blocked is not the same as being fixed.

## 8. Archiving and classical-Chinese compression

The hardest-core rule `R_K_ALLOC_CHECK` (43/43 support), together with the other three, was made into a law archive, compressed item by item into classical Chinese:

```
R_K_ALLOC_CHECK  135 B → 102 B  A call site allocates a pointer and performs a non-NULL check ⇒ that pointer satisfies non-NULL validation; 「曲突徙薪」.
R_K_LOCK_PAIR    141 B → 105 B  A call site locks a lock and another call site unlocks that lock ⇒ that lock satisfies pairing; 「如履薄冰」.
R_K_FREE          90 B →  90 B  (no dictionary hit, kept as-is)
R_K_MEM_SAFE     123 B → 123 B  (no dictionary hit, kept as-is)
Total             489 B → 420 B  14% saved
```

Three entries were added to the dictionary (all with classical sources): `曲突徙薪` from *Han Shu · Huo Guang Zhuan*, `厝火积薪》 in the same chapter, and `如履薄冰》` from *Shi Jing · Xiao Ya*. **Only known causal strings are replaced**, so coverage depends on the dictionary; 14% is a real figure, not embellished.

Read-back verification: `./aic_seed roundtrip` → `byte-for-byte identical (original 135 bytes → compressed 102 bytes)`.

Two archive layers:

```
Layer 1  archive store   data/session_archive.tar      112,640 B
Layer 2  compressed store data/session_archive.tar.xz     5,280 B   (xz compression 95.3%)
→ cold_repo/archive/kernel_laws.tar.xz        (commit f510f33)
```

The archive contains 1400+ lines of warm-memory fragments and `[LAW]` law archives; streaming decompression allows line-by-line read-back.

## 9. Full regression

```
isa 5 · compile_axiom 11 · assembly 21 · kernel_bootstrap 18 · multilang 16
bootstrap_meta 6 · rigor 15 · type 8 · kernel_harvest 131        total 231 cases
verdict mismatches = 0 (all nine suites pass)
```

Repository: 465 commits / 80 rule files / 4 kernel laws persisted with signatures.

## 10. Reproduction

```sh
make                                              # aic_seed + aic_harvest
./aic_harvest --dir linux-7.3/fs \
              --dir .../mm --dir .../kernel --dir .../drivers --dir .../net \
              --max-files 25 --max-lock 60 \
              -o kernel_harvest_training.txt -i evidence/harvest_index.tsv
sh train_all.sh                                   # nine suites, 231 cases
./aic_seed train kernel_probe_type.txt            # type-injection probes: 6/6 rejected
./aic_seed train kernel_probe_refute.txt          # counterexample probe: 100→25→0 deactivation
```
