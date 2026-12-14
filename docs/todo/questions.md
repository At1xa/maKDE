Open questions from the design rework. Work continues on other areas while
these wait; answer inline or delete a question once settled.

## Readability over line count

Earlier agent passes ("Compact ...", "Line Reducer") compressed the code into
per-file alias macros and comma-operator chains to cut lines. The rework
reverses that: aliases are expanded into the shared helpers and chains become
one statement per line, which adds lines. Each step is proven with
`scripts/irdiff.lua` (unoptimized IR) and `scripts/codegen.lua` (machine code).
Is readability the priority when it costs lines?

## Startup order against WindowServer injection

At `mak4 -p 1` the panel's first SkyLight topology query
(`SLSCopyManagedDisplaySpaces`) waits about 200 ms while the concurrent
WindowServer job injects its runtime; the same call takes under 1 ms on an
idle WindowServer. Starting the WindowServer job after the panel windows are
built would take that wait off the panel's critical path, but changes the
order in which styling and the panel appear. Should startup try that order?

## Concurrent sessions in one checkout

A Codex session edits and commits to this checkout at the same time as the
rework (for example `src/panel/window-query.c`). The rework leaves files with
another session's uncommitted changes alone. Should one session own the tree,
or should the rework move to its own branch?

## Automatic header dependencies in Makefile

`Makefile` currently lists header prerequisites by hand on each rule, so edits
to `.c` or `.h` files can miss rebuilds when a manual list drifts. macOS ships
GNU make, which supports `-MMD -MP` with `-include build/*.d`, but the suckless
lint rejects `-include` and `$(wildcard ...)` as GNU-make extensions. Should
`Makefile` stay strictly POSIX with manual dependency lists, or allow `-MMD -MP`
and `-include` (or a generated dependency file)?
