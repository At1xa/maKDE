Seed unvisited Space owners from native window order.

## Synopsis

`mak4_space_seed_fronts(state, topology)`

## Description

The Space fronts module fills missing front-app entries in *state*.
The caller runs on the main thread and supplies managed display topology;
a null topology queries the current displays.

Desktop and fullscreen WallSpace targets come from the Space topology module.
The window list is read in front-to-back order. Only ordinary, nontransparent
windows belonging to regular applications can seed a front.
Space membership comes from the UUID-admitted native window assignment query.

A fullscreen target accepts membership in its WallSpace or parent Space;
applications can retain the parent assignment while fullscreen. This seeds
the destination Global Menu before the desktop switch.

Each target keeps the first eligible owner. Existing fronts remain unchanged.
Application policy is read once per PID during a scan. Target keys are built
once, and scanning stops when every target has a front.
If every target already has a front, no window snapshot is taken.

The host separately records the current frontmost application for active Spaces.

## Files

- `src/panel/space-fronts.h`, `src/panel/panel-host.c`: Discovery and owner-policy cache.

- `src/panel/space-state.c`: Stored front-app entries.

- `src/menubar/spaces.h`, `src/menubar/surface.c`: Desktop and WallSpace target discovery.

## See Also

- [Space State](Space-State.md)
- [Spaces](../Overviews/Spaces.md)
- [Performance](../Overviews/Performance.md)
