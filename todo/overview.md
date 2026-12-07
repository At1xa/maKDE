Remaining KWin blur validation.

Contracts and probes are in [the blur reference](../docs/Overviews/Blur.md).

1. [ ] Obtain visual acceptance of Mission Control blur and compare KDE's
   overview behavior.
2. [ ] Make the live `make probe-backdrop-kwin` comparison match KWin's blur.
3. [ ] Replace macOS Mission Control's blur with KDE Overview's Qt FastBlur
   desktop algorithm in a future `overview` module, retiring the native
   material producer while keeping the Mission Control wallpaper fade runtime
   merged into `panel`.
4. [ ] Make Mission Control enter with the Spaces bar thumbnails expanded.
   Validate the WindowManager stage-transition contract before patching it.
5. [ ] Restore a standalone `overview` CLI module (`-o 1`, `0`, `-s`) once
   the KDE Overview blur replacement is implemented and validated.

Exact-build material findings for the next probe live in
`build/probe/overview-contract-26B131/`. REA's bounded decompilation of
`0x10047a85c` shows the native material producer clears the root's children
and creates its backdrop, fill and optional chameleon. Argument ownership,
callers, existing-instance migration and restoration require a focused probe
before replacement.
