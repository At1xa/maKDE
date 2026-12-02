# status-model-notify(3)

Deliver callbacks through a retained view snapshot.

## Synopsis

`src/menubar/status-model-notify.h`

## Description

mak4_status_model_notify() sends the named callback to a view and its children
on the main thread. The model adapter uses this function for backing-property
and effective-appearance changes while native status-window backing is retired.

Each view and its child array are retained before invoking that view's callback.
An application callback can remove or replace children without invalidating
the current traversal. Children in the captured array still receive the
callback; newly added children wait for a later notification.

The function releases each snapshot on normal return and while an Objective-C
exception unwinds. An exception propagates to the caller and stops further
delivery. The C module is compiled with exception unwinding enabled and adds
no Objective-C metadata to the unloadable status runtime.

Null views and null selector names do nothing.
A view without the requested callback still forwards notification to its children.

## See Also

- [status-lifecycle(9)](status-lifecycle.9)
- [status-swiftui-probe(8)](status-swiftui-probe.8)
