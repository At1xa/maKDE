# terms(7)

Words the mak4 manuals use.

The last line of an entry names the place of the word in the code.

- admitted build: An Apple image that passed the checks of mak4.
  mak4 checks the UUID and the instruction bytes before a patch or a call.
  Every address in the manuals belongs to an admitted build.
  Code: `admitted`, `admittedImage`.

- companion: A fullscreen title bar or toolbar window.
  WindowServer moves a companion with the menu bar.
  Code: `serverCompanions`.

- gate: A patch that stops the production of one native routine.
  Code: `gate` in `server-outputs.c`.

- hosted: Shown in a slot of the panel, not in the bar of Apple.
  The word applies to a status item and to a menu window.
  Code: `hostedFrame`.

- menu Space: The WindowServer object for a Space that has a menu bar.
  A menu Space is not the numeric Space ID of a client.
  Code: `menuSpaces`.

- output: The native `Menubar` window that WindowServer creates for a menu Space.
  Code: `serverOutputs`.

- owner: The process that owns a menu or a status item.
  Code: `owner`.

- panel: The mak4 replacement for the menu bar of Apple.
  Code: `panel-host.m`.

- probe: A program that checks one native routine in the process of the probe.
  A probe changes no live state.
  Command: **make probe-***name*.

- replicant: A copy that AppKit makes of a title window or of a status item.
  AppKit does the layout of each copy again on every update.
  Code: `NSStatusItemReplicant`, `_removeAllReplicants`.

- retire: Stop the production, registration and recreation of a part of the Apple bar.
  A hidden part or a covered part is not a retired part.
  Code: `retireNativeTitles()`.

- reveal: The fraction of the menu bar that a fullscreen Space shows, from 0 to 1.
  Code: `revealState`.

- runtime: Code that mak4 loads into a different process.
  Code: `runtime`.

## See Also

- [menu-ownership(7)](menu-ownership.7)
- [research-index(7)](research-index.7)
