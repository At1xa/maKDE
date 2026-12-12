# AI policy

Read this before you open a pull request or submit a patch.

Using AI is fine. Sending changes you can't explain is not, because you can't
answer questions about them and fixing them later falls on the maintainers.

## The rule

You are the author of everything you submit, however it was written. If you
can't explain a change without asking the tool that wrote it, it isn't ready.

## In practice

- **Be able to explain your changes.** You don't need to understand every single
  line, but reviewers may ask why a change is there and how it works. "The AI
  did it that way" isn't an answer, and neither is a pasted reply from it.
- **Run it.** Run `make test` locally (offline only; includes all C, LuaJIT and
  manual checks). For runtime changes, run the relevant live checks too. "Should
  work" means you didn't check. A fixed bug comes with a test.
- **Read the code around it first.** AI tools love writing a second version of
  something `mak4` already has, or introducing abstractions that fight the C99
  + LuaJIT codebase. Use what exists.
- **Keep it small.** If the diff is too big for you to read carefully, it's too
  big to review as well. Keep each patch focused on one change.
- **Write the description and comments yourself.** Short, or in imperfect
  English, is completely fine, and translators are fine too. A wall of
  generated text tells reviewers nothing about your changes.
- **Say what you used AI for.** It costs you nothing and tells reviewers where
  to look closer.
- **Verify private macOS claims.** Never guess offsets, private selectors,
  SkyLight/WindowServer behavior or symbols. Every private contract claim must
  be backed by exact-build Ghidra/`ipsw` analysis (`scripts/reverse`) or a minimal own-process/live
  probe you ran yourself.
- **Agents don't act alone.** Nothing gets opened, posted or pushed by an agent
  before a person has read and verified it.
- **It has to be yours to give.** The project is [AGPL-3.0](LICENSE), and that
  goes for generated code too. Zero Apple proprietary bytes, binaries,
  decompiled dumps or assets may be committed.
