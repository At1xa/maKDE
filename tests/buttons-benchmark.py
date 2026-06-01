#!/usr/bin/env python3
"""Real AppKit targets, no desktop-process injection; results include process startup."""
import ctypes, json, os, pathlib, plistlib, statistics, subprocess, tempfile, time, signal
ROOT = pathlib.Path(__file__).resolve().parents[1]
libproc = ctypes.CDLL('/usr/lib/libproc.dylib')
class Timebase(ctypes.Structure):
    _fields_ = [('numer',ctypes.c_uint32),('denom',ctypes.c_uint32)]
timebase=Timebase()
ctypes.CDLL('/usr/lib/libSystem.B.dylib').mach_timebase_info(ctypes.byref(timebase))
class TaskInfo(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint64) for name in ('virtual', 'resident', 'total_user', 'total_system', 'threads_user', 'threads_system')] + [(name, ctypes.c_int32) for name in ('policy','faults','pageins','cow','messages_sent','messages_received','syscalls_mach','syscalls_unix','csw','threadnum','running','priority')]
def info(pid):
    result = TaskInfo()
    if libproc.proc_pidinfo(pid, 4, 0, ctypes.byref(result), ctypes.sizeof(result)) != ctypes.sizeof(result):
        raise RuntimeError('cannot read task metrics')
    return {'resident_bytes':result.resident, 'virtual_bytes':result.virtual, 'cpu_ns':(result.total_user+result.total_system)*timebase.numer/timebase.denom, 'threads':result.threadnum}
def run(args, **kwargs):
    begin=time.perf_counter_ns()
    p=subprocess.run(args, text=True, capture_output=True, **kwargs)
    elapsed=(time.perf_counter_ns()-begin)/1e6
    if p.returncode: raise RuntimeError(p.stdout+p.stderr)
    return elapsed, p.stdout
results={}
with tempfile.TemporaryDirectory(prefix='mak4-buttons-bench-') as tmp:
    tmp=pathlib.Path(tmp)
    run(['make','-s','build/window-buttons','build/window-buttons.dylib'],cwd=ROOT)
    run(['clang++','-arch','arm64e','-fobjc-arc',str(ROOT/'tests/buttons-target.mm'),'-framework','AppKit','-framework','QuartzCore','-o',str(tmp/'target')])
    for sandbox in (False, True):
        ent={'com.apple.security.cs.disable-library-validation':True}
        if sandbox: ent['com.apple.security.app-sandbox']=True
        plist=tmp/'entitlements.plist'; plist.write_bytes(plistlib.dumps(ent))
        bundle=tmp/('sandbox-target.app' if sandbox else 'plain-target.app')
        (bundle/'Contents/MacOS').mkdir(parents=True)
        (bundle/'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier':'org.mak4.benchmark.sandbox' if sandbox else 'org.mak4.benchmark.plain','CFBundleExecutable':'target','CFBundlePackageType':'APPL','LSBackgroundOnly':True}))
        binary=bundle/'Contents/MacOS/target'
        binary.write_bytes((tmp/'target').read_bytes()); binary.chmod(0o755)
        run(['codesign','--force','--sign','-','--options','runtime','--entitlements',str(plist),str(bundle)])
        p=subprocess.Popen([str(binary)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            if p.stdout.readline().strip()!='ready': raise RuntimeError('target did not start: '+p.stderr.read())
            def draw():
                os.kill(p.pid, signal.SIGUSR1)
                result=json.loads(p.stdout.readline())
                assert result['supported'], result
                return result
            stock_draw=draw()
            before=info(p.pid)
            command=[str(ROOT/'build/window-buttons'),str(ROOT)]
            cold,report=run(command+['on','--pid',str(p.pid)])
            oxygen_draw=draw()
            assert all(w in (20,40) for w in oxygen_draw['widths']), oxygen_draw
            warm_draws=[draw()['draw_9000_ms'] for _ in range(5)]
            initial=info(p.pid)
            warm=[]; native=[]
            for _ in range(20):
                ms,out=run(command+['on','--pid',str(p.pid)])
                warm.append(ms)
                native.append(float(out.split(' ms:')[0].split()[-1]))
            run(command+['status','--pid',str(p.pid)])
            after=info(p.pid); time.sleep(2); idle=info(p.pid)
            off,_=run(command+['off','--pid',str(p.pid)])
            restored_draw=draw()
            assert restored_draw['widths'] == stock_draw['widths'], (stock_draw, restored_draw)
            restored=info(p.pid)
            # verify must fail after restore, with no reinstallation.
            verify=subprocess.run(command+['status','--pid',str(p.pid)],text=True,capture_output=True)
            assert verify.returncode != 0
            results['sandboxed' if sandbox else 'unsandboxed']={
                'cold_process_ms':cold,'cold_internal_ms':float(report.split(' ms:')[0].split()[-1]),
                'repeat_process_median_ms':statistics.median(warm),'repeat_internal_median_ms':statistics.median(native),
                'repeat_process_p95_ms':sorted(warm)[18], 'restore_process_ms':off,
                'stock_draw':stock_draw,'oxygen_draw':oxygen_draw,'oxygen_warm_draw_median_ms':statistics.median(warm_draws),'restored_draw':restored_draw,
                'baseline':before,'after_first_load':initial,'after_20_repeats':after,'restored':restored,
                'idle_cpu_ms_over_2s':(idle['cpu_ns']-after['cpu_ns'])/1e6,
                'resident_growth_20_repeats_bytes':after['resident_bytes']-initial['resident_bytes'],
                'virtual_growth_20_repeats_bytes':after['virtual_bytes']-initial['virtual_bytes']}
        finally:
            p.terminate(); p.wait(timeout=5)
    # LLDB baseline: a fresh non-sandboxed AppKit child, with the same dylib.
    p=subprocess.Popen([str(tmp/'plain-target.app/Contents/MacOS/target')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    try:
        assert p.stdout.readline().strip()=='ready'
        commands=tmp/'lldb.commands'
        library=str(ROOT/'build/window-buttons.dylib'); assets=str(ROOT/'assets/oxygen-buttons')
        commands.write_text('settings set symbols.enable-lldb-index-cache true\nsettings set symbols.enable-external-lookup false\nsettings set target.preload-symbols false\nsettings set target.memory-module-load-level minimal\nprocess attach --pid '+str(p.pid)+'\nthread select 1\nexpr -- (void*)dlopen('+json.dumps(library)+',2)\nexpr -- (const char*)((const char*(*)(const char*,const char*))dlsym((void*)-2,"mak4_buttons_call"))("set",'+json.dumps(assets)+')\nprocess detach\nquit\n')
        elapsed,out=run(['/usr/bin/xcrun','lldb','-x','-b','-s',str(commands)],timeout=30)
        assert 'PASS: window buttons' in out, out
        results['lldb']={'cold_process_ms':elapsed}
        # Upgrade a hook loaded from another image, then prove off reaches stock
        # AppKit rather than exposing the earlier Oxygen hook underneath.
        run(command+['on','--pid',str(p.pid)])
        assert all(w in (20,40) for w in draw()['widths'])
        run(command+['off','--pid',str(p.pid)])
        assert draw()['widths'] == stock_draw['widths']
        results['runtime_handoff']={'restore_stock_buttons':True}
    finally:
        p.terminate(); p.wait(timeout=5)
output=ROOT/'research/local/benchmarks/windowbuttons.json'
output.parent.mkdir(parents=True,exist_ok=True)
output.write_text(json.dumps(results,indent=2)+'\n')
print(json.dumps(results,indent=2))
