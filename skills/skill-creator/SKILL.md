---
name: skill-creator
description: Create or improve an Agent Skill (a folder with SKILL.md and optional scripts, references and assets). Use when the user asks to make, write, save, turn something into, or fix a skill, or wants a repeatable workflow captured for later.
license: MIT
---

# Creating a skill

A skill is a folder whose name equals the skill's `name`, holding `SKILL.md`:

```
my-skill/
├── SKILL.md          required: frontmatter + instructions
├── scripts/          optional: code the instructions tell you to run
├── references/       optional: longer docs, read only when needed
└── assets/           optional: templates, data files
```

## Where to save it

- For the user everywhere: `~/.skyrix-code/skills/<name>/` (Windows: `%USERPROFILE%\.skyrix-code\skills\<name>\`).
- For this project only (shared through the repository): `<project>/.skyrix/skills/<name>/`.

Ask which one when the user did not say. Writing outside the project needs the user's approval.

## SKILL.md

```markdown
---
name: pdf-forms
description: Fill in and read PDF forms. Use when the user mentions PDF forms, fillable fields or AcroForm.
---

# PDF forms

1. …
```

Rules (agentskills.io):
- `name`: 1–64 characters, lowercase letters, digits and hyphens, no leading, trailing or double hyphen; equal to the folder name.
- `description`: up to 1024 characters. Say what the skill does **and when to use it**, with the words a user would say. This is all the agent sees before loading the skill, so it decides whether the skill is ever used.
- Optional: `license`, `compatibility`, `metadata`, `allowed-tools`.

## Writing the instructions

1. Start from what the user does repeatedly: collect the steps, decisions and pitfalls from the conversation.
2. Write steps as imperatives, in the order they are done. Include the commands, file paths and checks that make the result correct.
3. Keep SKILL.md under ~500 lines. Move long material to `references/<topic>.md` and say when to read it.
4. Put code that must be exact into `scripts/` and tell the agent to run it rather than retype it.
5. Add one short example of input and expected output when the format matters.

## Finish

- Re-read the description: would an agent pick this skill for the user's next request? Adjust the trigger words.
- Tell the user where the skill was saved and that it appears in Settings → Skills.
