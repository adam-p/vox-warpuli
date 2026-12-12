#!/bin/sh
# test_hash.sh's hashes from the code the Deluge runs, NEON and assembly included: built for the Cortex-A9 with
# Bribeluge's compiler and flags, and run in qemu-arm (in WSL, from Git Bash). About three minutes on 16 threads.
#   test_hash_arm.sh <bribeluge> <out.txt>
# The hashes differ from the desktop's (another math library): compare two runs of this. It checks the output, not the
# speed: qemu doesn't model the processor's timing.
#
# qemu-arm, once, without installing it, in WSL:
#   mkdir -p ~/vocoder-audit/qemu && cd ~/vocoder-audit/qemu
#   apt-get download qemu-user-static && dpkg -x qemu-user-static*.deb .
set -e
bribeluge=$1 out=$2
here=$(cd "$(dirname "$0")" && pwd -W)
deluge=$bribeluge/src/deluge
voice_models=$deluge/dsp/vocoder/vox_warpuli
work=$(mktemp -d -p "$here")
trap 'rm -rf "$work"' EXIT
# Semihosting has no entropy source; the C library only needs the symbol
echo 'extern "C" int _getentropy(void*, unsigned) { return -1; }' > "$work/entropy.cc"
# The flags of the vocoder's files in a Release build (dsp/CMakeLists.txt)
"$bribeluge"/toolchain/v*/win32-x86_64/arm-none-eabi-gcc/bin/arm-none-eabi-g++.exe -w -DNDEBUG -DVOCODER_BENCH=1 \
	-D_GNU_SOURCE -std=gnu++23 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm -funsafe-math-optimizations \
	-ffast-math -fsigned-char -O2 -fsplit-loops -funswitch-loops -finline-functions -fno-fast-math -fno-math-errno \
	-I"$voice_models" -I"$deluge" -I"$here/../src" "$here/test_hash.cc" "$(cygpath -m "$work/entropy.cc")" \
	"$voice_models/warps/dsp/modulator.cc" "$voice_models/warps/dsp/oscillator.cc" \
	"$voice_models/stmlib/dsp/units.cc" "$voice_models/stmlib/utils/random.cc" --specs=rdimon.specs \
	-o "$(cygpath -m "$work/test_hash.elf")"
cp "$here/../recordings/dynamic.wav" "$work/"
cat > "$work/run.sh" <<'RUN'
cd "$(dirname "$0")"
for model in 1 2 3 4 5 6; do
	~/vocoder-audit/qemu/usr/bin/qemu-arm-static -cpu cortex-a9 test_hash.elf dynamic.wav $model > $model.txt &
done
wait
RUN
MSYS_NO_PATHCONV=1 wsl.exe -- bash "$(cygpath -m "$work" | sed 's|^\(.\):|/mnt/\L\1|')/run.sh"
cat "$work"/[1-6].txt | tr -d '\r' > "$out"
wc -l "$out"
