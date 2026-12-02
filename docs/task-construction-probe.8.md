# task-construction-probe(8)

Measure task-view construction without windows.

## Synopsis

**build/task-construction-probe** *ROOT*

## Description

The probe reads the regular running applications and constructs three task
views from one immutable item array. The output separates view initialization
from item population, in milliseconds measured with the Core Animation clock.
*ROOT* supplies the checkout's task artwork.

The probe creates no windows, starts no model subscription and invokes no
application actions. The retained views are released when the probe exits.
These timings isolate task-view work from panel background rendering, host
readiness and complete command latency.

## Files

- `scripts/task-construction-probe.m`: Probe source.

- `src/panel/task-applet.m`: Task view implementation.

## See Also

- [panel(7)](panel.7)
- [performance(7)](performance.7)
