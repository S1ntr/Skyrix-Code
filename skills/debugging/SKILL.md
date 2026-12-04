---
name: debugging
description: Find the root cause of a bug, crash, failing test or wrong output before changing code. Use when something fails, throws, hangs, behaves differently than expected, or "worked yesterday".
license: MIT
---

# Debugging

Fix causes, not symptoms. Do not change code until the cause is known.

1. **Reproduce.** Find the exact command, input and environment that fail. Run it and read the full error, including the first error in the log, not only the last line.
2. **Narrow it down.**
   - Read the code on the failing path; follow the data from input to the wrong result.
   - Check recent changes: `git log -p -- <file>`, `git diff`, or `git bisect` when a known good version exists.
   - Add a temporary log or assertion at the point where the value first becomes wrong.
3. **State the cause** in one sentence ("X is empty because Y runs before Z"). If you cannot, keep narrowing; do not guess-fix.
4. **Fix the cause** with the smallest change that makes the reasoning true. Look for the same mistake elsewhere.
5. **Prove it.** Add or update a test that fails before the fix and passes after. Run the original reproduction and the relevant test suite.
6. **Clean up** temporary logs and assertions.

Report the cause, the fix and how it was verified. If something could not be verified, say so.
