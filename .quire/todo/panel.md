High-priority panel and Dock replacement bugs (above overview blur replacement).

## 3. Minimize animations target disabled Dock positions + injection audit

Minimizing apps animates toward their disabled native Dock icon positions
instead of their icons in the `mak4` panel, showing native minimize-target
state is still active and wasting memory.

- Locate where minimize target positions are stored/computed (apps, `Dock`,
  and/or `WindowServer`) and disable the redundant native storage modularly so
  positions are stored in no more places than native macOS.
- If stored/computed in `WindowServer`, inject `mak4`'s target calculation logic
  directly into `WindowServer` so targets are computed in place without repeated
  re-injection.
- Audit all other `mak4` injections for the same pattern so no injection needs
  repeated updates except when `mak4` modules are toggled.
