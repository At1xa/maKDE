# Performance constraints

Drawing uses cached artwork and text; no file reads, application queries or global
window enumeration belong in drawing or per-frame reveal updates.

Panel coverage takes a shared snapshot on window, application, Space and display
events. Reveal frames use scheduleRevealMeasure rather than scheduleMeasure;
windowSnapshots reports actual coverage snapshots. AX move/resize observations
and the Plasma touch debounce drive docking without polling.

Background opacity uses Core Animation and cached translucent/solid frames.
Unchanged targets preserve the existing animation. Docking animation must reuse
background windows and stretch artwork instead of rebuilding surfaces per frame.

Task views share immutable artwork and icon caches. Workspace/preference events
coalesce updates; unchanged snapshots preserve existing views. Bookmark resolution
is cached and refreshed only for relevant model changes or explicit actions.

Folder previews use four workers, directory-level FSEvents and a bounded image
cache. Clock timers align with the next minute and are disabled when unused.
Status source hosts keep layout active for gesture correctness; do not freeze an
interactive host as a rendering optimization.

`MAK4_PROFILE_PANEL=1` logs background/content/remote/display/commit durations;
`panel status` reports animationFrames and animationMaxMs. These are own-process
timings, not whole-desktop measurements.

Run `make test` for functional safeguards. Record the machine, scenario and
sample count with a measurement. A short idle observation or synthetic click
fixture does not establish whole-desktop performance.
