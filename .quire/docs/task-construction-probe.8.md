measure task-view construction without windows

## SYNOPSIS

**build/task-construction-probe** *ROOT*

## DESCRIPTION

The probe reads the regular running applications and constructs three task
views from one immutable item array. The output separates view initialization
from item population, in milliseconds measured with the Core Animation clock.
*ROOT* supplies the checkout's task artwork.

The probe creates no windows, starts no model subscription and invokes no
application actions. The retained views are released when the probe exits.
These timings isolate task-view work from panel background rendering, host
readiness and complete command latency.

## FILES

`scripts/task-construction-probe.m`
: Probe source.

`src/panel/task-applet.m`
: Task view implementation.

## SEE ALSO

panel(7), performance(7)
