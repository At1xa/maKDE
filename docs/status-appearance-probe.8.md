# status-appearance-probe(8)

Verify appearance changes in retired SwiftUI items.

## Synopsis

**make probe-status-swiftui-appearance AUTO_INSTALL=0**

## Description

The extended SwiftUI fixture sets only its retained window appearance to Aqua,
Dark Aqua and Aqua again. Each change must reach the hosting view, publish
different pixels and preserve visible button text. A subsequent control action
must update state and publish another changed frame.

The C receiver hashes active pixel bytes without row padding. Each stage
requires the same unbacked window model and cleared native registration fields.
The fixture restores the original window appearance before native restoration.

A separate own-process accessibility client enables the fixture's SwiftUI tree.
The requester must already have accessibility access. The probe changes no
system appearance or accessibility preferences.

## Exit Status

Zero means every appearance, action, pixel and restoration assertion passed.
Nonzero means a build, requester or fixture assertion failed.

## See Also

- [status-swiftui-probe(8)](status-swiftui-probe.8)
- [status-lifecycle(9)](status-lifecycle.9)

## Caveats

The probe covers an explicit model-window override. System-wide appearance
propagation remains unverified. Native status windows can use a menu-bar
appearance independently of the application's appearance.
