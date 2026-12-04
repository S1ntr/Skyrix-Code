---
name: writing-tests
description: Write or extend automated tests that prove behaviour, using the project's existing test framework and style. Use when the user asks for tests, test coverage, a regression test for a fix, or test-driven development.
license: MIT
---

# Writing tests

1. **Learn the project's setup first.** Find the test folder, framework and runner (look at existing tests, `package.json`, `pyproject.toml`, `CMakeLists.txt`, `Cargo.toml`, CI config). Copy the style of the nearest existing test.
2. **Decide what to prove.** One behaviour per test: the normal case, the edge cases (empty, limits, unicode, large), and the error cases. For a bug fix, write the test that reproduces the bug first and watch it fail.
3. **Write the test.**
   - Name it after the behaviour (`rejectsExpiredToken`, not `test3`).
   - Arrange – act – assert; assert on results the user cares about, not on internals.
   - No network or real accounts: use the project's fakes or a local fake server; temporary folders for files.
   - Deterministic: no sleeps for timing, no dependence on test order or the current date.
4. **Run it** with the project's runner, then the whole related suite. A test that never failed proves little: break the code briefly to see it fail when in doubt.
5. **Report** which behaviours are now covered and anything still untested.
