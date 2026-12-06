# Contributing

Thanks for wanting to improve Skyrix Code.

## How changes come in

- Every change goes in as a pull request against `main`. The maintainer reviews it and
  decides whether and when it is merged.
- Keep a pull request to one change. Describe what it changes and why, and how you checked
  it (build, tests, screenshots for UI changes in the dark and the light theme).
- Build and run the tests before you open it: `cmake --preset dev && cmake --build --preset dev`
  and `ctest --preset dev`.
- Commit messages follow [Conventional Commits](https://www.conventionalcommits.org)
  (`feat: …`, `fix: …`, `docs: …`).

## Sign-off (Developer Certificate of Origin)

Contributions are accepted under the project's license, GPL-3.0. There is no contributor
license agreement. Instead, each commit carries a sign-off line saying you have the right
to submit it under that license, as described in the
[Developer Certificate of Origin](https://developercertificate.org):

    Signed-off-by: Your Name <you@example.com>

`git commit -s` adds it for you.

## Reporting bugs

Open an issue with what you did, what you expected and what happened instead, your
operating system and the app's version. For security problems see `SECURITY.md` and do
not open a public issue.
