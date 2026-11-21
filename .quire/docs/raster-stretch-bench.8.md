measure compact mask construction

## SYNOPSIS

**build/raster-stretch-bench**

## DESCRIPTION

The benchmark creates an own-process eight-bit mask with 6400 columns and
120 rows. Asymmetric borders surround a constant middle region.
The benchmark compacts the same mask 100 times and reports the mean elapsed
milliseconds from a monotonic clock.
Each returned image is released before the next iteration.

**make probe-raster-stretch** builds the benchmark and writes output to
`build/probe/raster-stretch.txt`.
This measures mask compaction, not complete panel startup or interaction.

## FILES

`scripts/raster-stretch-bench.c`
: Benchmark source.

`src/menubar/raster-stretch.c`
: Production compaction implementation.

## SEE ALSO

panel-rasters(7), performance(7)
