"""Cortex-M4 cycle estimates for bench/m4_kernels.cc, by emulation.

  uv run tools/m4_profile.py [--hops N]

Links bench/m4_kernels.cc with the Warps firmware compiler flags (stmlib
makefile.inc, f4xx) and the toolchain's newlib, runs the entry points in the
Unicorn emulator on realistic input, records every executed instruction and
every taken branch, and prices them with Cortex-M4 timings (ARM DDI 0439,
tables 3-1 and 7-1):
  - a load or store that directly follows a load or store costs one cycle
    less (pipelining);
  - a taken branch, call or return costs 2 cycles of pipeline refill.
Flash wait states and bus contention are not modelled. The result is
calibrated against warps::SaturatingAmplifier, which the Warps source states
costs 5.8% CPU per channel.

The emulated core is a Cortex-A15 in Thumb state: same Thumb-2 and VFPv4
instructions, and Unicorn can enable its FPU directly. Only the instruction
stream is taken from the emulator; the timings are the M4's.

Requires renders/fortuneteller/inputs/ (run tools/render_set.py first).
"""
import argparse
import re
import shutil
import struct
import subprocess
import sys
import wave
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from elftools.elf.elffile import ELFFile
from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, Uc
from unicorn.arm_const import (UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_A15)

sys.path.insert(0, str(Path(__file__).parent))
import eval_vocoder  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
EURORACK = ROOT.parent / 'eurorack'
OUT = ROOT / 'build' / 'm4'
ELF = OUT / 'm4_kernels.elf'
INPUTS = ROOT / 'renders' / 'fortuneteller' / 'inputs'

# stmlib/makefile.inc: CCFLAGS, CPPFLAGS, f4xx ARCHFLAGS and defines.
CFLAGS = ['-g', '-O2', '-std=gnu++17', '-fasm', '-finline', '-finline-functions-called-once',
          '-fdata-sections', '-ffunction-sections', '-fshort-enums',
          '-fno-move-loop-invariants', '-fno-unwind-tables', '-mcpu=cortex-m4', '-mthumb',
          '-mfloat-abi=hard', '-mfpu=fpv4-sp-d16', '-mthumb-interwork', '-funroll-loops',
          '-fno-exceptions', '-fno-rtti', '-DGCC_ARMCM4', '-DSTM32F40_41xxx', '-DSTM32F4XX',
          '-DARM_MATH_CM4', '-D__FPU_PRESENT', f'-I{EURORACK}', f'-I{ROOT / "src"}']
ENTRY_POINTS = ['BenchLpcInit', 'BenchLpcProcess', 'BenchSaturatingAmplifierInit',
                'BenchSaturatingAmplifier', 'BenchSrcInit', 'BenchSrcDown3', 'BenchSrcUp3',
                'kSizeofLpcVocoder', 'kSizeofSaturatingAmplifier', 'kSizeofSrcDown3',
                'kSizeofSrcUp3']
LDFLAGS = ['-nostartfiles', '--specs=nosys.specs', '-T', str(ROOT / 'bench' / 'm4_emulation.ld'),
           '-Wl,--gc-sections', *[f'-Wl,-u,{name}' for name in ENTRY_POINTS], '-lm']

FLASH, FLASH_SIZE = 0x08000000, 0x100000
RAM, RAM_SIZE = 0x20000000, 0x40000
RETURN_ADDRESS = FLASH + FLASH_SIZE - 0x100  # Never executed: emulation stops here.
STACK_TOP = RAM + RAM_SIZE

CPU_HZ = 168e6
WARPS_BLOCK = 60                      # Samples per audio callback at 96 kHz.
BLOCKS_PER_SECOND = 96000 / WARPS_BLOCK
BLOCK_BUDGET = CPU_HZ / BLOCKS_PER_SECOND
HOP = 256                             # kHop in src/lpc_vocoder.h.
HOPS_PER_SECOND = 32000 / HOP
STATED_AMPLIFIER_SHARE = 0.058        # warps/dsp/modulator.cc comment.
STATED_NORMALIZATION_SHARE = 0.008    # warps/warps.cc comment.
TAKEN_BRANCH_PENALTY = 2

LOADS = {'ldr', 'ldrh', 'ldrb', 'ldrsh', 'ldrsb', 'vldr'}
STORES = {'str', 'strh', 'strb', 'vstr'}


def tool(name):
    path = shutil.which(name)
    if path is None:
        sys.exit(f'{name} not found on PATH (scoop install extras/gcc-arm-none-eabi)')
    return path


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    result = subprocess.run([tool('arm-none-eabi-g++'), *CFLAGS, str(ROOT / 'bench' / 'm4_kernels.cc'),
                             *LDFLAGS, '-o', str(ELF)], capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(result.stderr)
    return subprocess.run([tool('arm-none-eabi-objdump'), '-d', '-l', '-C', '--no-show-raw-insn',
                           str(ELF)], check=True, capture_output=True, text=True).stdout


def base_cycles(mnemonic, operands):
    m = mnemonic.split('.')[0]
    if m in ('vmla', 'vmls', 'vnmla', 'vnmls', 'vfma', 'vfms', 'vfnma', 'vfnms'):
        return 3
    if m in ('vdiv', 'vsqrt'):
        return 14
    if m in ('vldmia', 'vstmia', 'vldmdb', 'vstmdb', 'vldm', 'vstm', 'vpush', 'vpop'):
        return 1 + max(1, len(re.findall(r'\b[sd]\d+\b', operands)))
    if m in LOADS:
        return 2
    if m in ('ldrd', 'strd'):
        return 3
    if m in STORES:
        return 1 if m != 'vstr' else 2
    if m in ('ldm', 'ldmia', 'stm', 'stmia', 'stmdb', 'push', 'pop'):
        return 1 + max(1, len(re.findall(r'\b(r\d+|lr|pc|fp|sl|ip)\b', operands)))
    if m in ('sdiv', 'udiv'):
        return 6
    if m.startswith('it') and len(m) <= 4:
        return 0
    return 1


class Listing:
    """Per-address instruction cost, memory-access class, function and source line."""

    def __init__(self, text):
        self.cost, self.is_load, self.is_memory, self.function, self.location = {}, {}, {}, {}, {}
        function, location = '?', None
        for raw in text.splitlines():
            header = re.match(r'^([0-9a-f]+) <(.+)>:$', raw)
            if header:
                function, location = header.group(2), None
                continue
            source = re.match(r'^(.*[\\/])?([^\\/:]+):(\d+)( \(discriminator \d+\))?$', raw)
            if source:
                location = f'{source.group(2)}:{source.group(3)}'
                continue
            insn = re.match(r'^\s+([0-9a-f]+):\s+(\S+)\s*(.*)$', raw)
            if insn:
                address, mnemonic = int(insn.group(1), 16), insn.group(2)
                m = mnemonic.split('.')[0]
                self.cost[address] = base_cycles(mnemonic, insn.group(3))
                self.is_load[address] = m in LOADS
                self.is_memory[address] = m in LOADS or m in STORES
                self.function[address] = function
                self.location[address] = location


class Emulator:
    def __init__(self, listing):
        self.listing = listing
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        self.uc.mem_map(FLASH, FLASH_SIZE)
        self.uc.mem_map(RAM, RAM_SIZE)
        self.symbols = {}
        with open(ELF, 'rb') as f:
            elf = ELFFile(f)
            for segment in elf.iter_segments():
                if segment['p_type'] == 'PT_LOAD' and segment['p_filesz']:
                    self.uc.mem_write(segment['p_vaddr'], segment.data())
            for symbol in elf.get_section_by_name('.symtab').iter_symbols():
                if symbol.name:
                    self.symbols[symbol.name] = symbol['st_value'] & ~1
            heap = elf.get_section_by_name('.bss')
            self.heap = (heap['sh_addr'] + heap['sh_size'] + 15) & ~15
        cpacr = self.uc.reg_read(UC_ARM_REG_C1_C0_2)
        self.uc.reg_write(UC_ARM_REG_C1_C0_2, cpacr | (0xF << 20))
        self.uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        # One hook for the whole session: Unicorn does not add hooks to code it
        # has already translated, so a hook added later would miss warm code.
        self.profile = None
        self.uc.hook_add(UC_HOOK_CODE, self._hook)

    def _hook(self, uc, address, size, user_data):
        if self.profile is not None:
            self.profile.hook(uc, address, size, user_data)

    def allocate(self, size):
        address = self.heap
        self.heap = (self.heap + size + 15) & ~15
        if self.heap > STACK_TOP - 0x8000:
            raise MemoryError('emulated RAM exhausted')
        return address

    def array(self, values, dtype):
        data = np.ascontiguousarray(values, dtype=dtype).tobytes()
        address = self.allocate(len(data))
        self.uc.mem_write(address, data)
        return address

    def word(self, name):
        return struct.unpack('<I', self.uc.mem_read(self.symbols[name], 4))[0]

    def call(self, name, *args, profile=None):
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.uc.reg_write(register, value)
        self.uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
        self.uc.reg_write(UC_ARM_REG_LR, RETURN_ADDRESS | 1)
        self.profile = profile
        try:
            self.uc.emu_start(self.symbols[name] | 1, RETURN_ADDRESS)
        finally:
            self.profile = None


class Profile:
    """Counts executed instructions, pipelined loads/stores and taken branches."""

    def __init__(self, listing):
        self.listing = listing
        self.executed = Counter()
        self.pipelined = Counter()
        self.taken = Counter()
        self.previous = None
        self.previous_end = None

    def hook(self, uc, address, size, _):
        self.executed[address] += 1
        previous = self.previous
        if previous is not None:
            if address != self.previous_end:
                self.taken[previous] += 1
            if self.listing.is_memory.get(address) and self.listing.is_memory.get(previous):
                self.pipelined[address] += 1
        self.previous = address
        self.previous_end = address + size

    def cycles_by_address(self):
        cost = self.listing.cost
        result = {}
        for address, count in self.executed.items():
            result[address] = (cost.get(address, 1) * count - self.pipelined[address]
                               + TAKEN_BRANCH_PENALTY * self.taken[address])
        return result

    def total(self):
        return sum(self.cycles_by_address().values())

    def breakdown(self, key):
        groups = defaultdict(int)
        for address, c in self.cycles_by_address().items():
            groups[key(address)] += c
        return sorted(groups.items(), key=lambda kv: -kv[1])


def chord(samples, sample_rate):
    t = np.arange(samples) / sample_rate
    notes = [45, 52, 55, 60]
    saw = sum(2 * ((440 * 2 ** ((n - 69) / 12) * t) % 1.0) - 1 for n in notes)
    return 0.18 * saw


WARMUP_HOPS = 4
MEASURED_HOPS = 6
CALLS = 10  # Calls of the amplifier and converter kernels; the first is discarded.


def bench_inputs():
    """Inputs shared by this emulation and firmware/warps_bench, so that both
    run the kernels on bit-identical data."""
    modulator_32k, _ = eval_vocoder.load(str(INPUTS / 'modulator_32k.wav'))
    modulator_96k, _ = eval_vocoder.load(str(INPUTS / 'modulator_96k.wav'))
    span = (WARMUP_HOPS + MEASURED_HOPS) * HOP
    start = 32000  # 1 s in: past the leading silence of the recording.
    block_input = modulator_96k[96000:96000 + CALLS * WARPS_BLOCK]
    return {
        'modulator': modulator_32k[start:start + span].astype(np.float32),
        # Quantized to 16 bits so that the desktop render sees identical input.
        'carrier': (np.round(chord(span, 32000) * 32767) / 32768).astype(np.float32),
        'amplifier_in': np.repeat(np.round(block_input * 32767), 2).astype(np.int16),
        'src_in': block_input.astype(np.float32),
    }


def output_rms(samples):
    """RMS of the measured hops' output: compared between emulation and hardware."""
    measured = samples[WARMUP_HOPS * HOP:]
    return float(np.sqrt(np.mean(np.square(measured, dtype=np.float64))))


def write_wav(path, samples, sample_rate):
    pcm = np.clip(np.round(np.asarray(samples) * 32767), -32768, 32767).astype('<i2')
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sample_rate)
        w.writeframes(pcm.tobytes())


def validate(emulator, out, span, warmup, modulator_samples, carrier_samples):
    """Checks the emulated ARM build against the desktop render on the same
    input, so that an emulator setup error cannot pass as a cycle count."""
    emulated = np.frombuffer(emulator.uc.mem_read(out, span * 4), dtype='<f4')
    write_wav(OUT / 'validate_modulator.wav', modulator_samples, 32000)
    write_wav(OUT / 'validate_carrier.wav', carrier_samples, 32000)
    render = ROOT / 'build' / ('render.exe' if sys.platform == 'win32' else 'render')
    subprocess.run([str(render), '--method', 'lpc', '--modulator', str(OUT / 'validate_modulator.wav'),
                    '--carrier', str(OUT / 'validate_carrier.wav'),
                    '--out', str(OUT / 'validate_desktop.wav')], check=True)
    desktop, _ = eval_vocoder.load(str(OUT / 'validate_desktop.wav'))
    a, b = emulated[warmup * HOP:span], desktop[warmup * HOP:span]
    # The desktop output is 16-bit; allow for that and for FMA rounding.
    error_db = 20 * np.log10(np.sqrt(np.mean((a - b) ** 2)) / np.sqrt(np.mean(b ** 2)) + 1e-12)
    print(f'Validation: emulated vs desktop output, error {error_db:.1f} dB relative to signal')
    if not np.all(np.isfinite(a)) or error_db > -40:
        sys.exit('validation failed: the emulated build does not reproduce the desktop output')


def measure(emulator, name, args, calls):
    """Runs `calls` calls (each a tuple of extra args, or the same args), returns per-call totals."""
    totals = []
    for i in range(calls):
        profile = Profile(emulator.listing)
        emulator.call(name, *args(i), profile=profile)
        totals.append(profile)
    return totals


def main():
    argparse.ArgumentParser(description=__doc__.splitlines()[0]).parse_args()
    listing = Listing(build())
    emu = Emulator(listing)
    inputs = bench_inputs()
    warmup, span = WARMUP_HOPS, (WARMUP_HOPS + MEASURED_HOPS) * HOP

    modulator = emu.array(inputs['modulator'], np.float32)
    carrier = emu.array(inputs['carrier'], np.float32)
    out = emu.allocate(span * 4)
    vocoder = emu.allocate(emu.word('kSizeofLpcVocoder'))
    emu.call('BenchLpcInit', vocoder)
    for hop in range(warmup):
        emu.call('BenchLpcProcess', vocoder, modulator + hop * HOP * 4, carrier + hop * HOP * 4,
                 out + hop * HOP * 4)
    lpc = measure(emu, 'BenchLpcProcess',
                  lambda i: (vocoder, modulator + (warmup + i) * HOP * 4,
                             carrier + (warmup + i) * HOP * 4, out + (warmup + i) * HOP * 4),
                  MEASURED_HOPS)

    amplifier = emu.allocate(emu.word('kSizeofSaturatingAmplifier'))
    emu.call('BenchSaturatingAmplifierInit', amplifier)
    amplifier_in = emu.array(inputs['amplifier_in'], np.int16)
    amplifier_out = emu.allocate(WARPS_BLOCK * 4)
    amplifier_raw = emu.array(np.zeros(WARPS_BLOCK), np.float32)
    amp = measure(emu, 'BenchSaturatingAmplifier',
                  lambda i: (amplifier, amplifier_in + i * WARPS_BLOCK * 4, amplifier_out,
                             amplifier_raw), CALLS)[1:]

    down, up = (emu.allocate(emu.word('kSizeofSrcDown3')), emu.allocate(emu.word('kSizeofSrcUp3')))
    emu.call('BenchSrcInit', down, up)
    src_in = emu.array(inputs['src_in'], np.float32)
    src_out = emu.allocate(WARPS_BLOCK * 4)
    src_down = measure(emu, 'BenchSrcDown3',
                       lambda i: (down, src_in + i * WARPS_BLOCK * 4, src_out), CALLS)[1:]
    src_up = measure(emu, 'BenchSrcUp3',
                     lambda i: (up, src_in + i * 20 * 4, src_out), CALLS)[1:]

    validate(emu, out, span, warmup, inputs['modulator'], inputs['carrier'])
    emulated_out = np.frombuffer(emu.uc.mem_read(out, span * 4), dtype='<f4')
    print(f'Output RMS of the measured hops: {output_rms(emulated_out):.6f}')

    lpc_hop = np.array([p.total() for p in lpc])
    amp_call = np.mean([p.total() for p in amp])
    down_call = np.mean([p.total() for p in src_down])
    up_call = np.mean([p.total() for p in src_up])
    calibration = STATED_AMPLIFIER_SHARE * BLOCK_BUDGET / amp_call

    print('Model cycles per call (uncalibrated)')
    print(f'  LPC hop (256 samples @ 32 kHz): mean {lpc_hop.mean():,.0f}, max {lpc_hop.max():,.0f} '
          f'over {MEASURED_HOPS} hops')
    print(f'  SaturatingAmplifier (60 samples): {amp_call:,.0f}')
    print(f'  SrcDown3 (60 -> 20 samples): {down_call:,.0f}   SrcUp3 (20 -> 60): {up_call:,.0f}')
    print(f'\nCalibration: stated 5.8% of the {BLOCK_BUDGET:,.0f}-cycle block budget = '
          f'{STATED_AMPLIFIER_SHARE * BLOCK_BUDGET:,.0f} cycles; model {amp_call:,.0f} '
          f'-> factor {calibration:.2f}')

    def share(cycles_per_second):
        return 100 * cycles_per_second * calibration / CPU_HZ

    lpc_share = share(lpc_hop.mean() * HOPS_PER_SECOND)
    src_share = share((2 * down_call + up_call) * BLOCKS_PER_SECOND)
    stock_share = 100 * (2 * STATED_AMPLIFIER_SHARE + STATED_NORMALIZATION_SHARE)
    print('\nAverage CPU at 168 MHz (calibrated)')
    print(f'  LPC vocoder (order 40, carrier order 4):        {lpc_share:5.1f}%')
    print(f'  Sample-rate conversion (2 x down, 1 x up):      {src_share:5.1f}%')
    print(f'  Stock: input amplifiers x2 + normalization:     {stock_share:5.1f}%  (stated in source)')
    print(f'  Total:                                          {lpc_share + src_share + stock_share:5.1f}%')

    block_other = (2 * down_call + up_call) * calibration + stock_share / 100 * BLOCK_BUDGET
    whole_hop_block = lpc_hop.max() * calibration + block_other
    spread_block = lpc_hop.max() * calibration * 20 / HOP + block_other
    print(f'\nWorst 60-sample block, budget {BLOCK_BUDGET:,.0f} cycles')
    print(f'  whole hop processed in one block: {whole_hop_block:,.0f} '
          f'({100 * whole_hop_block / BLOCK_BUDGET:.0f}%)')
    print(f'  hop spread evenly over blocks:    {spread_block:,.0f} '
          f'({100 * spread_block / BLOCK_BUDGET:.0f}%)')

    combined = Profile(listing)
    for p in lpc:
        combined.executed.update(p.executed)
        combined.pipelined.update(p.pipelined)
        combined.taken.update(p.taken)
    hop_total = combined.total()
    print('\nLPC hop by function')
    for name, c in combined.breakdown(lambda a: listing.function.get(a, '?'))[:8]:
        print(f'  {100 * c / hop_total:5.1f}%  {name[:100]}')
    print('\nLPC hop by source line (top 12)')
    for name, c in combined.breakdown(lambda a: listing.location.get(a) or listing.function.get(a, '?'))[:12]:
        print(f'  {100 * c / hop_total:5.1f}%  {name}')


if __name__ == '__main__':
    main()
