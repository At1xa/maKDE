#!/usr/bin/env python3
"""Remove raw backup copies only after verifying their compressed equivalent."""
import gzip, hashlib, os, pathlib, sys
root=pathlib.Path(sys.argv[1] if len(sys.argv)>1 else 'backups')
before=after=count=0
for manifest in root.glob('**/manifest.tsv'):
    for line in manifest.read_text().splitlines():
        if not line or line.startswith('#'): continue
        name, original, replacement=line.split('\t')
        for side,digest in [('original',original),('replacement',replacement)]:
            p=manifest.parent/side/name
            if not p.exists(): continue
            data=p.read_bytes()
            if hashlib.sha256(data).hexdigest()!=digest: raise RuntimeError(f'Checksum mismatch: {p}')
            dest=p.with_name(p.name+'.gz'); tmp=dest.with_name(dest.name+'.tmp')
            with gzip.open(tmp,'wb',compresslevel=6) as f: f.write(data)
            if gzip.decompress(tmp.read_bytes())!=data: raise RuntimeError(f'Round-trip mismatch: {p}')
            os.chmod(tmp,0o600); os.replace(tmp,dest)
            before+=p.stat().st_size; after+=dest.stat().st_size; count+=1; p.unlink()
print(f'Verified and removed {count} raw duplicate copies: {before/2**20:.1f} -> {after/2**20:.1f} MiB; saved {(before-after)/2**20:.1f} MiB.')
