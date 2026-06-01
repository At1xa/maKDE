#!/usr/bin/env python3
"""Reproducible fixtures; cold means mak4 disk cache only, never the OS/Quick Look cache."""
import json, os, pathlib, shutil, subprocess, statistics, tempfile
root = pathlib.Path(tempfile.mkdtemp(prefix='mak4-preview-bench.'))
folders = root / 'folders'; folders.mkdir()
ff = '/opt/homebrew/bin/ffmpeg'
def run(*args):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for kind in ('images', 'videos', 'pdfs', 'audio-art', 'audio-no-art', 'subfolders'):
    (folders / kind).mkdir()
cover = root / 'cover.jpg'
run('sips', '-s', 'format', 'jpeg', 'assets/oxygen/apps/kde/256.png', '--out', str(cover))
for i in range(4):
    shutil.copyfile(cover, folders / 'images' / f'{i}.jpg')
# Include a valid large image (6 MiB of trailing padding is ignored when decoding).
with (folders / 'images' / 'large.jpg').open('wb') as f:
    f.write(cover.read_bytes()); f.write(b'\0' * (6 << 20))
for ext, codec in [('mp4','libx264'),('mkv','libx264'),('webm','libvpx-vp9')]:
    run(ff, '-y', '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=10', '-t', '2', '-c:v', codec, str(folders / 'videos' / ('clip.'+ext)))
# Minimal one-page PDF with valid cross references.
objects = [b'<< /Type /Catalog /Pages 2 0 R >>', b'<< /Type /Pages /Kids [3 0 R] /Count 1 >>', b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 300] /Resources << >> /Contents 4 0 R >>', b'<< /Length 25 >>\nstream\n0 0 1 rg 20 20 200 200 re f\nendstream']
pdf = b'%PDF-1.4\n'; offsets=[0]
for i, obj in enumerate(objects,1):
    offsets.append(len(pdf)); pdf += str(i).encode()+b' 0 obj\n'+obj+b'\nendobj\n'
xref=len(pdf); pdf += b'xref\n0 5\n0000000000 65535 f \n'+b''.join(f'{n:010d} 00000 n \n'.encode() for n in offsets[1:])+f'trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n'.encode()
for i in range(4): (folders / 'pdfs' / f'{i}.pdf').write_bytes(pdf)
for i in range(4):
    plain = folders / 'audio-no-art' / f'{i}.flac'
    run(ff, '-y', '-f', 'lavfi', '-i', 'sine=frequency=440:duration=1', str(plain))
    run(ff, '-y', '-i', str(plain), '-i', str(cover), '-map', '0:a', '-map', '1:v', '-c', 'copy', '-disposition:v', 'attached_pic', str(folders / 'audio-art' / f'{i}.flac'))
for i in range(240): (folders / 'subfolders' / f'folder-{i:03}').mkdir()
cache=pathlib.Path.home()/'Library/Caches/mak4/thumbnails'
results=[]
for repeat in range(7):
    for state in ('cold','warm'):
        if state=='cold': shutil.rmtree(cache, ignore_errors=True)
        data=json.loads(subprocess.check_output(['build/preview-benchmark',str(folders)]))
        prev=0
        for row in data:
            cpu=row.pop('cpu_ms_cumulative'); row['cpu_ms']=cpu-prev; prev=cpu
            row.update(state=state, run=repeat+1); results.append(row)
output=pathlib.Path('research/local/benchmarks/preview.json')
output.parent.mkdir(parents=True,exist_ok=True)
output.write_text(json.dumps({'fixtures':str(root),'runs':results},indent=2)+'\n')
print('Fixtures:',root,flush=True)
print(f"{'folder':12} {'state':5} {'n':>2} {'median_ms':>9} {'max_ms':>8} {'med_cpu_ms':>10} {'peak_MiB':>8}")
for kind in sorted({r['folder'] for r in results}):
    for state in ('cold','warm'):
        rows=[r for r in results if r['folder']==kind and r['state']==state]
        ms=[r['ms'] for r in rows]
        cpu=[r['cpu_ms'] for r in rows]
        peak=max((r['peak_bytes'] for r in rows), default=0)
        print(f"{kind:12} {state:5} {len(rows):>2} {statistics.median(ms):9.2f} {max(ms):8.2f} {statistics.median(cpu):10.2f} {peak/2**20:8.1f}",flush=True)
