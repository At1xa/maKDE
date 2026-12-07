The WindowServer answer for the visibility of a menu bar.

Control Center only opens tray popups when WindowServer reports the menu bar as
visible.
This patch answers visibility queries for Spaces whose native menu output is
retired.

AppKit asks WindowServer whether the menu bar of the active Space is visible.
WindowServer answers "not visible" for a Space without an output.
`src/menubar/menu-visibility.c` supplies the answer while the outputs are retired.
`server-visibility.c` retains the instruction admission and branch stub.

Control Center depends on the answer:

1. `+[NSMenu _requestMenuBarVisibility:alreadyInState:completionBlock:]` waits for a reveal when the bar is not visible.
2. Without an output, that reveal never completes.
3. Control Center presents a module only from the completion block.
4. No popup opens.

The addresses belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

## Native Query

`+[NSMenuBarPresentationInstance _isFrontMenuBarVisible]` calls `CGSIsMenuBarVisibleOnSpace`, MIG `0x7334`.
The server handler is `_XIsMenuBarVisibleOnSpace()`, at `0x185fdc740`.
The handler loads the output of the Space at `0x185fdc7a4`.

- Null output: The handler branches to the reply store `0x185fdc824` and answers 0.

- Output: The handler answers the flag of the output window, `+0x87c` bit 9.

A stationary bar must also satisfy this condition:

```
min(reveal Space+0x80, session +0x20 → +0xe0 → +0x290 → +0xe0) > 0
```

## Replacement

`server-visibility.c` replaces the four words at `0x185fdc7a4` with a branch to a stub.

- Space with an output: The stub runs the four Apple words and continues at `0x185fdc7b4`.

- Space without an output, stationary bar — The stub answers from the same minimum.

- Space without an output, other bar — The stub answers from the reveal alone.

The flag is the flag of the replacement panel.

- **outputs-retire**: Installs the stub after the companion placement and before the gate.

- **outputs-restore**: Removes the stub after the outputs return.

- **outputs-status**: Counts the answers for Spaces without an output.

Measured values with the outputs retired:

| Value | Without the stub | With the stub |
| --- | --- | --- |
| `_isFrontMenuBarVisible` | 0 | 1 |
| `alreadyInState` | 0 | 1 |

The values with the stub equal the values with the Apple outputs.

## Verification

**make test-menu-visibility AUTO_INSTALL=0** checks reveal-only answers and
stationary session limits. The test covers missing session links, nonfinite
values and answer counters without native outputs or WindowServer requests.
The stationary comparison runs against the recovered FCMP/FCSEL instructions,
including NaN in either operand and signed zero.

## Notifications

`update_menu_status_on_space()`, at `0x185cf9b94`, sends the visibility notifications `0x515` and `0x516`.
The two known calls are in `rebuild_one_menu_bar()`, after the `+0xb3` return.
A rebuild that stops at that return also omits the two calls.
The panel host uses the server reveal notification described in
[Space lifecycle](../Overviews/Spaces.md), without subscribing to these notifications
or querying front-bar visibility.

## See Also

- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Menu Outputs](Menu-Outputs.md)
