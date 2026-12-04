---
name: commit-message
description: Write a clear commit message (Conventional Commits) from the staged or recent changes, and commit when asked. Use when the user asks to commit, write a commit message, or describe changes for git.
license: MIT
---

# Commit messages

1. Look at what will be committed: `git diff --staged` (or `git diff` when nothing is staged, and ask whether to stage it). Check `git log --oneline -10` for the project's existing style and follow it.
2. Never commit files that look like secrets (`.env`, keys, credentials); warn the user instead.
3. Write the message:

```
<type>(<scope>): <what changed, imperative, ≤ 72 chars>

<why: the problem or goal, and anything a reviewer must know; wrap at 72>
```

- `type`: feat, fix, refactor, perf, test, docs, build, ci, chore.
- `scope`: the area changed (optional).
- The subject says what the change does, not how ("fix crash when the list is empty").
- Mention breaking changes with `BREAKING CHANGE:` in the body.

4. Commit with the message only when the user asked to commit; otherwise show it.
