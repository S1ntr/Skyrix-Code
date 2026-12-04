---
name: code-review
description: Review code changes for bugs, security problems, missing tests and needless complexity. Use when the user asks to review a diff, a branch, a pull request, recent changes or "my code" before committing or merging.
license: MIT
---

# Code review

## Collect the change

- Uncommitted work: `git diff` and `git diff --staged`; new files: `git status --porcelain`.
- A branch: `git diff <base>...HEAD` (base is usually `main`); list commits with `git log --oneline <base>..HEAD`.
- Read every changed file in full around the changed lines, not only the hunks: most bugs sit in the code the change interacts with.

## What to look for, in order

1. **Correctness**: wrong conditions, off-by-one, null/empty cases, error paths that are ignored, state that is not reset, concurrency and ordering.
2. **Security**: untrusted input reaching shell, SQL, paths or HTML; secrets in code or logs; missing permission checks.
3. **Data and compatibility**: migrations, changed formats, public APIs and their callers.
4. **Tests**: is the new behaviour covered, including the failure case? Would the test fail without the fix?
5. **Simplicity**: duplicated logic, dead code, abstractions with one user, unclear names.

Do not report formatting or taste unless it hides a real problem.

## Report

- List findings most severe first. For each: `file:line`, what goes wrong, a concrete scenario (input → wrong result), and the fix.
- Separate confirmed problems from things to verify.
- If nothing is wrong, say so plainly; do not invent findings.
- Do not change code during the review unless the user asked for fixes.
