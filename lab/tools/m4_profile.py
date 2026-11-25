"""Cortex-M4 cycle estimates for bench/m4_kernels.cc and bench/m4_firmware.cc,
by emulation.

  uv run tools/m4_profile.py

Links each with the Warps firmware compiler flags (stmlib makefile.inc, f4xx)
and the toolchain's newlib, runs the entry points in the Unicorn emulator on
realistic input, records every executed instruction and every taken branch,
and prices them with Cortex-M4 timings (ARM DDI 0439, tables 3-1 and 7-1):
  - a load or store that directly follows a load or store costs one cycle
    less (pipelining);
  - a taken branch, call or return costs 2 cycles of pipeline refill.
Flash wait states and bus contention are not modelled.

bench/m4_kernels.cc holds the kernels that firmware/warps_bench times on a
Warps; their hardware/model ratios (HARDWARE_RATIO) calibrate the model.
bench/m4_firmware.cc runs the fork's warps::Modulator as the firmware does;
its CPU estimate is the model cycles scaled by the LPC vocoder's ratio.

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
EURORACK = ROOT.parent              # The repository, the fork: lpc_vocoder.h.
STOCK_EURORACK = ROOT / 'stock'     # Stock Warps and stmlib: a worktree at tag upstream-base.
OUT = ROOT / 'build' / 'm4'
INPUTS = ROOT / 'renders' / 'fortuneteller' / 'inputs'

# stmlib/makefile.inc: CCFLAGS, CPPFLAGS, f4xx ARCHFLAGS and defines.
CFLAGS = ['-g', '-O2', '-std=gnu++17', '-fasm', '-finline', '-finline-functions-called-once',
          '-fdata-sections', '-ffunction-sections', '-fshort-enums',
          '-fno-move-loop-invariants', '-fno-unwind-tables', '-mcpu=cortex-m4', '-mthumb',
          '-mfloat-abi=hard', '-mfpu=fpv4-sp-d16', '-mthumb-interwork', '-funroll-loops',
          '-fno-exceptions', '-fno-rtti', '-DGCC_ARMCM4', '-DSTM32F40_41xxx', '-DSTM32F4XX',
          '-DARM_MATH_CM4', '-D__FPU_PRESENT']

# bench/m4_kernels.cc: the LPC vocoder and stock Warps kernels, the ones
# firmware/warps_bench times on hardware. The fork's warps/dsp directory
# provides lpc_vocoder.h; every "warps/..." include resolves to stock Warps.
KERNELS = {
    'elf': OUT / 'm4_kernels.elf',
    # units.cc: stmlib's semitone tables, for the formant filter.
    'sources': [ROOT / 'bench' / 'm4_kernels.cc', STOCK_EURORACK / 'stmlib' / 'dsp' / 'units.cc'],
    'includes': [STOCK_EURORACK, EURORACK / 'warps' / 'dsp'],
    'entry_points': ['BenchLpcInit', 'BenchLpcProcess', 'BenchLpcAnalyze',
                     'BenchSaturatingAmplifierInit', 'BenchSaturatingAmplifier', 'BenchSrcInit',
                     'BenchSrcDown3', 'BenchSrcUp3', 'kSizeofLpcVocoder',
                     'kSizeofSaturatingAmplifier', 'kSizeofSrcDown3', 'kSizeofSrcUp3'],
}
# bench/m4_firmware.cc: the fork's warps::Modulator, as the firmware runs it.
FIRMWARE = {
    'elf': OUT / 'm4_firmware.elf',
    'sources': [ROOT / 'bench' / 'm4_firmware.cc', EURORACK / 'warps' / 'dsp' / 'modulator.cc',
                EURORACK / 'warps' / 'dsp' / 'oscillator.cc', EURORACK / 'stmlib' / 'dsp' / 'units.cc',
                EURORACK / 'stmlib' / 'utils' / 'random.cc'],
    'includes': [EURORACK],
    # warps/makefile's addition. The kernels keep the flags HARDWARE_RATIO was measured with.
    'cflags': ['-ffp-contract=off'],
    'entry_points': ['BenchModulatorInit', 'BenchModulatorFollow', 'BenchModulatorProcess',
                     'BenchModulatorAnalyze', 'BenchModulatorFreeze',
                     'BenchModulatorFreezeSwitch', 'kSizeofModulator',
                     'kModulatorBlockSize'],
}

FLASH, FLASH_SIZE = 0x08000000, 0x100000
RAM, RAM_SIZE = 0x20000000, 0x80000
RETURN_ADDRESS = FLASH + FLASH_SIZE - 0x100  # Never executed: emulation stops here.
STACK_TOP = RAM + RAM_SIZE
STACK_PAINTED = 0x8000  # Bytes below STACK_TOP checked for the stack's depth.
STACK_PAINT = b'\xa5' * STACK_PAINTED
FREEZE_SWITCH = -1      # In place of a freeze's note: the freeze switch.

CPU_HZ = 168e6
STOCK_BLOCK = 60                      # Samples per stock audio callback (96 kHz).
FIRMWARE_BLOCK = 20                   # kBlockSize in the fork's warps/warps.cc (32 kHz).
BLOCKS_PER_SECOND = 32000 / FIRMWARE_BLOCK  # 1600, as stock.
BLOCK_BUDGET = CPU_HZ / BLOCKS_PER_SECOND
HOP = 256                             # kHop in warps/dsp/lpc_vocoder.h.
HOPS_PER_SECOND = 32000 / HOP
# Hardware cycles / model cycles per kernel, measured on a Warps with
# firmware/warps_bench built from commit 982b23b (LPC hop 517,410 vs 469,866;
# SaturatingAmplifier 5,718 vs 5,267; SrcDown3 4,863 vs 4,537; SrcUp3 3,148
# vs 3,084). Re-measure after changes that alter the code's shape. The
# firmware's Modulator, mostly LPC vocoder, is scaled by the LPC ratio.
HARDWARE_RATIO = {'lpc': 1.10, 'amplifier': 1.09, 'src_down': 1.07, 'src_up': 1.02}
TAKEN_BRANCH_PENALTY = 2

LOADS = {'ldr', 'ldrh', 'ldrb', 'ldrsh', 'ldrsb', 'vldr'}
STORES = {'str', 'strh', 'strb', 'vstr'}


def tool(name):
    path = shutil.which(name)
    if path is None:
        sys.exit(f'{name} not found on PATH (scoop install extras/gcc-arm-none-eabi)')
    return path


def build(target):
    """Builds KERNELS or FIRMWARE; returns its disassembly with source lines."""
    OUT.mkdir(parents=True, exist_ok=True)
    ldflags = ['-nostartfiles', '--specs=nosys.specs', '-T', str(ROOT / 'bench' / 'm4_emulation.ld'),
               '-Wl,--gc-sections', *[f'-Wl,-u,{name}' for name in target['entry_points']], '-lm']
    result = subprocess.run([tool('arm-none-eabi-g++'), *CFLAGS, *target.get('cflags', []),
                             *[f'-I{path}' for path in target['includes']],
                             *[str(path) for path in target['sources']],
                             *ldflags, '-o', str(target['elf'])], capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(result.stderr)
    return subprocess.run([tool('arm-none-eabi-objdump'), '-d', '-l', '-C', '--no-show-raw-insn',
                           str(target['elf'])], check=True, capture_output=True, text=True).stdout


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
    def __init__(self, listing, elf_path):
        self.listing = listing
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        self.uc.mem_map(FLASH, FLASH_SIZE)
        self.uc.mem_map(RAM, RAM_SIZE)
        self.symbols = {}
        with open(elf_path, 'rb') as f:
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
        """Calls an entry point with up to four word arguments; returns r0."""
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.uc.reg_write(register, value)
        self.uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
        self.uc.reg_write(UC_ARM_REG_LR, RETURN_ADDRESS | 1)
        self.profile = profile
        try:
            self.uc.emu_start(self.symbols[name] | 1, RETURN_ADDRESS)
        finally:
            self.profile = None
        return self.uc.reg_read(UC_ARM_REG_R0)

    def paint_stack(self):
        self.uc.mem_write(STACK_TOP - STACK_PAINTED, STACK_PAINT)

    def stack_depth(self):
        """Bytes of the stack written since paint_stack()."""
        data = bytes(self.uc.mem_read(STACK_TOP - STACK_PAINTED, STACK_PAINTED))
        return STACK_PAINTED - (len(data) - len(data.lstrip(b'\xa5')))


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
    block_input = modulator_96k[96000:96000 + CALLS * STOCK_BLOCK]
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


def run_firmware(listing, inputs, carrier_shape, voice_model, variation_percent, follow,
                 freeze_note=None):
    """Runs the bench input through the firmware's Modulator block by block,
    with the chord on input 1 (left; silent with an internal carrier, where
    input 1 works the freeze switch) and the modulator on input 2 (right).
    With freeze_note, freezes at the start of the measured half: in the
    vocoder, playing the voice at that note; or with FREEZE_SWITCH, the switch
    in the zone. A freeze runs the input six times over, so that it has
    something to hold by then.
    Returns the model cycles of Process() per block and of Analyze() per
    analyzed hop over the second half, the RMS of the main output there, and
    the stack's depth in Process() and in Analyze()."""
    emu = Emulator(listing, FIRMWARE['elf'])
    frames = np.empty((len(inputs['modulator']), 2), np.int16)
    frames[:, 0] = np.round(inputs['carrier'] * 32768) if carrier_shape == 0 else 0
    frames[:, 1] = np.clip(np.round(inputs['modulator'] * 32768), -32768, 32767)
    if freeze_note is not None:
        frames = np.tile(frames, (6, 1))
    block = emu.word('kModulatorBlockSize')
    modulator = emu.allocate(emu.word('kSizeofModulator'))
    emu.call('BenchModulatorInit', modulator, carrier_shape, voice_model, variation_percent)
    emu.call('BenchModulatorFollow', modulator, follow)
    data = emu.array(frames, np.int16)
    out = emu.allocate(frames.nbytes)
    blocks = len(frames) // block
    first_measured = blocks // 2
    process, analyze = [], []
    process_stack = analyze_stack = 0
    for b in range(blocks):
        measured = b >= first_measured
        if b == first_measured and freeze_note is not None:
            if freeze_note == FREEZE_SWITCH:
                emu.call('BenchModulatorFreezeSwitch', modulator)
            else:
                emu.call('BenchModulatorFreeze', modulator, freeze_note)
        process_profile = Profile(listing) if measured else None
        emu.paint_stack()
        emu.call('BenchModulatorProcess', modulator, data + b * block * 4, out + b * block * 4,
                 profile=process_profile)
        process_stack = max(process_stack, emu.stack_depth())
        analyze_profile = Profile(listing) if measured else None
        emu.paint_stack()
        analyzed = emu.call('BenchModulatorAnalyze', modulator, profile=analyze_profile)
        analyze_stack = max(analyze_stack, emu.stack_depth())
        if measured:
            process.append(process_profile.total())
            if analyzed:
                analyze.append(analyze_profile.total())
    output = np.frombuffer(emu.uc.mem_read(out, frames.nbytes), dtype='<i2').reshape(-1, 2)
    main_output = output[first_measured * block:blocks * block, 0] / 32768.0
    rms = float(np.sqrt(np.mean(main_output ** 2)))
    if not analyze or rms == 0.0:
        sys.exit('firmware emulation produced no analysis or no output')
    return np.array(process), np.array(analyze), rms, process_stack, analyze_stack


def main():
    argparse.ArgumentParser(description=__doc__.splitlines()[0]).parse_args()
    listing = Listing(build(KERNELS))
    emu = Emulator(listing, KERNELS['elf'])
    inputs = bench_inputs()
    warmup, span = WARMUP_HOPS, (WARMUP_HOPS + MEASURED_HOPS) * HOP

    modulator = emu.array(inputs['modulator'], np.float32)
    carrier = emu.array(inputs['carrier'], np.float32)
    out = emu.allocate(span * 4)
    vocoder = emu.allocate(emu.word('kSizeofLpcVocoder'))
    emu.call('BenchLpcInit', vocoder)
    synthesis, analysis = [], []
    for hop in range(warmup + MEASURED_HOPS):
        offset = hop * HOP * 4
        process = (vocoder, modulator + offset, carrier + offset, out + offset)
        if hop < warmup:
            emu.call('BenchLpcProcess', *process)
            emu.call('BenchLpcAnalyze', vocoder)
        else:
            synthesis += measure(emu, 'BenchLpcProcess', lambda _: process, 1)
            analysis += measure(emu, 'BenchLpcAnalyze', lambda _: (vocoder,), 1)

    amplifier = emu.allocate(emu.word('kSizeofSaturatingAmplifier'))
    emu.call('BenchSaturatingAmplifierInit', amplifier)
    amplifier_in = emu.array(inputs['amplifier_in'], np.int16)
    amplifier_out = emu.allocate(STOCK_BLOCK * 4)
    amplifier_raw = emu.array(np.zeros(STOCK_BLOCK), np.float32)
    amp = measure(emu, 'BenchSaturatingAmplifier',
                  lambda i: (amplifier, amplifier_in + i * STOCK_BLOCK * 4, amplifier_out,
                             amplifier_raw), CALLS)[1:]

    down, up = (emu.allocate(emu.word('kSizeofSrcDown3')), emu.allocate(emu.word('kSizeofSrcUp3')))
    emu.call('BenchSrcInit', down, up)
    src_in = emu.array(inputs['src_in'], np.float32)
    src_out = emu.allocate(STOCK_BLOCK * 4)
    src_down = measure(emu, 'BenchSrcDown3',
                       lambda i: (down, src_in + i * STOCK_BLOCK * 4, src_out), CALLS)[1:]
    src_up = measure(emu, 'BenchSrcUp3',
                     lambda i: (up, src_in + i * 20 * 4, src_out), CALLS)[1:]

    validate(emu, out, span, warmup, inputs['modulator'], inputs['carrier'])
    emulated_out = np.frombuffer(emu.uc.mem_read(out, span * 4), dtype='<f4')
    print(f'Output RMS of the measured hops: {output_rms(emulated_out):.6f}')

    synthesis_hop = np.array([p.total() for p in synthesis])
    analysis_hop = np.array([p.total() for p in analysis])
    lpc_hop = synthesis_hop + analysis_hop
    amp_call = np.mean([p.total() for p in amp])
    down_call = np.mean([p.total() for p in src_down])
    up_call = np.mean([p.total() for p in src_up])

    print(f'Model cycles per call (LPC: per hop of 256 samples @ 32 kHz, over {MEASURED_HOPS} hops)')
    print(f'  LPC Process (audio interrupt): mean {synthesis_hop.mean():,.0f}, '
          f'max {synthesis_hop.max():,.0f}')
    print(f'  LPC Analyze (main loop):       mean {analysis_hop.mean():,.0f}, '
          f'max {analysis_hop.max():,.0f}')
    print(f'  SaturatingAmplifier (60 samples): {amp_call:,.0f}')
    print(f'  SrcDown3 (60 -> 20 samples): {down_call:,.0f}   SrcUp3 (20 -> 60): {up_call:,.0f}')
    print('  (the stock kernels are timed for the hardware calibration only)')

    firmware_listing = Listing(build(FIRMWARE))
    ratio = HARDWARE_RATIO['lpc']
    print(f'\nFirmware: the fork\'s Modulator at 32 kHz, {FIRMWARE_BLOCK}-sample blocks, '
          f'formant shift on (model cycles x {ratio})')
    # (warps::CarrierShape (4: FM), warps::VoiceModel, variation in percent, whether the
    # pitch follows the voice, name, and for a freeze, its note)
    cases = ((0, 0, 0, 0, 'vocoder, external carrier'),
             (1, 0, 50, 0, 'vocoder (ring modulation), saw'),
             (2, 0, 50, 1, 'vocoder (ring modulation), swarm, following'),
             (3, 0, 0, 0, 'vocoder, noise'),
             (1, 1, 0, 0, 'channel vocoder (fast release), saw'),
             (2, 1, 0, 0, 'channel vocoder (fast release), swarm'),
             (0, 1, 50, 0, 'channel vocoder, external carrier'),
             (1, 2, 50, 1, 'choir (one saw), saw, following'),
             (1, 2, 0, 1, 'choir (one saw, full digital effect), saw, following'),
             (1, 2, 82, 1, 'choir (full swarm, phaser at full feedback), saw, following'),
             (1, 2, 100, 1, 'choir (full swarm, phaser, full digital effect), saw, following'),
             (2, 2, 100, 1, 'choir (full swarm, phaser, full digital effect), swarm, following'),
             (2, 3, 8, 0, 'chords (unison, close: 8 saws), swarm'),
             (2, 3, 66, 0, 'chords (major, open, octave below: 28 saws), swarm'),
             (1, 3, 66, 0, 'chords (major, open, octave below: 4 saws), saw'),
             (3, 3, 66, 0, 'chords (major, open, octave below: 4 combs), noise'),
             (1, 4, 50, 0, 'formant filter (talking filter), saw'),
             (2, 4, 0, 1, 'formant filter (dirty end, output drive full), swarm, following'),
             (2, 4, 100, 1, 'formant filter (pretty end, output drive full), swarm, following'),
             (1, 5, 100, 0, 'whisper (full comb), saw under it'),
             (2, 5, 100, 0, 'whisper (full comb), swarm under it'),
             (4, 0, 0, 1, 'vocoder, FM, following'),
             (4, 1, 0, 0, 'channel vocoder (dirty end), FM'),
             (4, 2, 100, 1, 'choir (full swarm, phaser, full digital effect), FM, following'),
             (4, 3, 66, 0, 'chords (major, open, octave below: 4 FM voices), FM'),
             (4, 4, 100, 1, 'formant filter (pretty end, output drive full), FM, following'),
             (4, 5, 100, 0, 'whisper (full comb), FM under it'),
             (1, 0, 0, 0, 'freeze at C3, saw', 48),
             (1, 0, 0, 0, 'freeze at B5 (a grain every 32 samples), saw', 83),
             (1, 0, 50, 0, 'freeze switch, vocoder (ring modulation), saw', FREEZE_SWITCH),
             (2, 2, 100, 1, 'freeze switch, choir (full swarm, phaser, full digital effect), swarm, following', FREEZE_SWITCH),
             (2, 4, 100, 1, 'freeze switch, formant filter (pretty end, output drive full), swarm, following', FREEZE_SWITCH),
             (1, 1, 50, 0, 'freeze switch, channel vocoder (bands scanned), saw', FREEZE_SWITCH),
             (2, 1, 0, 0, 'freeze switch, channel vocoder (dirty end), swarm', FREEZE_SWITCH),
             (2, 1, 94, 0, 'freeze switch, channel vocoder (singing, Timbre 0.94), swarm', FREEZE_SWITCH))
    deepest_process = deepest_analyze = 0
    for carrier_shape, voice_model, variation_percent, follow, name, *freeze_note in cases:
        process, analyze, rms, process_stack, analyze_stack = run_firmware(
            firmware_listing, inputs, carrier_shape, voice_model, variation_percent, follow, *freeze_note)
        deepest_process = max(deepest_process, process_stack)
        deepest_analyze = max(deepest_analyze, analyze_stack)
        interrupt_share = process.mean() * ratio / BLOCK_BUDGET
        cpu = 100 * (process.mean() * BLOCKS_PER_SECOND + analyze.mean() * HOPS_PER_SECOND) * ratio / CPU_HZ
        analysis_ms = 1000 * analyze.max() * ratio / (CPU_HZ * (1 - interrupt_share))
        print(f'  {name}: average CPU {cpu:.1f}%; audio interrupt mean '
              f'{100 * interrupt_share:.0f}%, worst block '
              f'{100 * process.max() * ratio / BLOCK_BUDGET:.0f}% of {BLOCK_BUDGET:,.0f} cycles; '
              f'Analyze {analysis_ms:.1f} ms of the {1000 / HOPS_PER_SECOND:.0f} ms hop; '
              f'output RMS {rms:.3f}')
    print('  Not modelled: CvScaler::Read, Ui::Poll, the codec driver, Ui::DoEvents.')
    print(f'  Stack: deepest Process() {deepest_process:,} bytes, deepest Analyze() '
          f'{deepest_analyze:,} bytes; the interrupt lands on top of the main loop.')

    combined = Profile(listing)
    for p in synthesis + analysis:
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
