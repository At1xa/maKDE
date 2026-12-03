Remaining KWin blur validation.

Contracts and probes are in [the blur reference](../docs/Overviews/Blur.md).

1. [ ] Obtain visual acceptance of Mission Control blur and compare KDE's
   overview behavior.
2. [ ] Make the live `make probe-backdrop-kwin` comparison match KWin's blur.
3. [ ] Replace macOS Mission Control's blur with KDE Overview's blur in a
   future `overview` module (while keeping the Mission Control wallpaper fade
   runtime merged into `panel`). The additional wallpaper overlay has been
   removed; the native material producer replacement remains. Use KDE
   Overview's Qt FastBlur desktop algorithm, with the native producer retired,
   rather than substituting the panel's dual-Kawase backdrop settings for the
   desktop algorithm.
4. [ ] Make Mission Control enter with the Spaces bar thumbnails expanded.
   Validate the WindowManager stage-transition contract before patching it.
5. [ ] Restore a standalone `overview` CLI module (`on`, `off`, `status`) once
   the KDE Overview blur replacement is implemented and validated.

Exact-build material findings for the next probe are in
`build/probe/overview-contract-26B131/`. REA's bounded decompilation of
`0x10047a85c` confirms the native material producer clears the root's children
and creates its backdrop, fill and optional chameleon. Its argument ownership,
all callers, existing-instance migration and restoration still need a focused
probe before replacement. The raw decompilation does not establish those
contracts by itself.

Panel reveal delivery, fullscreen parent-space owner seeding, destination pose
settling and backdrop refresh were installed in commit `428f890`. The full local
suite and installed Mission Control fade cycle passed. The capture probe
reproduced lost blur after alpha-zero and window ordering; marking the owned
backdrop for display restored the reference pixels. This does not validate the
unfinished Overview desktop renderer or its transition performance.
