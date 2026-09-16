#!/bin/bash
# Differential check of mak4_reveal_travel against SkyLight's own instructions.
# Executes only the hash-verified arithmetic span, in this disposable process.
# Needs the extracted SkyLight in the research directory (see mak4-research(7)).
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
skylight="${MAK4_RESEARCH:-$ROOT/../mak4-research}/local/binaries/SkyLight"
out="$ROOT/build/probe/native-reveal-differential"
start=0x185CF9564 end=0x185CF95BC
want_uuid=995BCBDD-5656-3D16-BFA1-0AB357C2A13E
want_sha=b89fc8833b5cc4c3b6af6f9302c95f8cd4493277b500b033b09a1dca47e31948

[[ $(uname -m) == arm64 ]] || { echo 'SKIP: needs Apple silicon'; exit 2; }
[[ -f $skylight ]] || { echo "SKIP: $skylight not extracted"; exit 2; }
loads=$(otool -l "$skylight" 2>/dev/null)
uuid=$(awk '/cmd LC_UUID/{u=1} u&&/uuid/{print $2; exit}' <<<"$loads")
[[ $uuid == "$want_uuid" ]] || { echo "FAIL: SkyLight UUID $uuid, expected $want_uuid"; exit 1; }

# File offset of the span: the LC_SEGMENT_64 whose vmaddr range contains it.
offset='' segment=0
while read -r key value _; do
  case $key in
    cmd) [[ $value == LC_SEGMENT_64 ]] && segment=1 || segment=0 ;;
    vmaddr) address=$((value)) ;;
    fileoff) fileoff=$value ;;
    filesize)
      if ((segment && address <= start && end <= address + value)); then
        offset=$((fileoff + start - address)); break
      fi ;;
  esac
done <<<"$loads"
[[ -n $offset ]] || { echo 'FAIL: span is not inside a file-backed segment'; exit 1; }

mkdir -p "$out"
dd if="$skylight" of="$out/original.arm64.bin" bs=1 skip=$offset count=$((end - start)) 2>/dev/null
sha=$("$ROOT/build/mak4-hash" -a 256 "$out/original.arm64.bin" | cut -d' ' -f1)
[[ $sha == "$want_sha" ]] || { echo 'FAIL: native instruction bytes differ; refusing to execute them'; exit 1; }

# The span makes no calls. Its two direct branches land at +0x6c/+0x70, kept by
# 20 bytes of padding; d10-d15 are callee-saved under the arm64 ABI.
cat >"$out/oracle.S" <<'ASM'
.text
.p2align 2
.globl _originalTravel
_originalTravel:
 stp d10, d11, [sp, #-48]!
 stp d12, d13, [sp, #16]
 stp d14, d15, [sp, #32]
 fmov d11, d0
 fmov d10, d1
 fmov d13, d2
 fmov s14, s3
 fmov d12, xzr
 .incbin "original.arm64.bin"
 .space 20
 fmov d5, d12
 fmov d0, d11
 ldp d14, d15, [sp, #32]
 ldp d12, d13, [sp, #16]
 ldp d10, d11, [sp], #48
 ret
ASM
(cd "$out" && clang++ -arch arm64e -std=c++17 -O2 -Wall -Wextra -Werror "$ROOT/tests/reveal-native.cpp" oracle.S "$ROOT/build/reveal-state.o" -o differential)
"$out/differential"
