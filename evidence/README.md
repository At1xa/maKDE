# Evidence

Working documentation is indexed by research-index(7) (via quire). Evidence files are immutable
analysis or measurement inputs, not competing descriptions of the implementation.

contracts/ retains native contracts, image identity, static findings and structured
fixture results. measurements/ retains raw measurement output. Ignored raw probe
sources, analysis sessions and reference inputs are under ../local/evidence/.
The path-map.tsv there records renamed source notes with their SHA-256; the
inventory.sha256 records all audited inputs. Original research/local/NAME paths
in retained records resolve under research/local/evidence/NAME, with path-map.tsv
providing renamed exceptions.

Identical schemas are retained with their session bundles. Identical before/after
snapshots are retained when equality is the restoration evidence. Matching bytes
alone do not make those records redundant. Empty duplicate notes carry no findings.
