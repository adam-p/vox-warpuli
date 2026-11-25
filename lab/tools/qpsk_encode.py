"""Encodes a firmware .bin as a WAV for the Mutable Instruments QPSK audio
bootloader (STM32F4 modules such as Warps).

  uv run tools/qpsk_encode.py firmware.bin [-o firmware.wav]

Python 3 port of stm_audio_bootloader/qpsk/encoder.py and
stm_audio_bootloader/audio_stream_writer.py by Emilie Gillet (MIT licence),
restricted to the stm32f4 target without scrambling, as used by
warps/makefile (-t stm32f4 -s 48000 -b 12000 -c 6000 -p 256). The signal is
computed exactly as in the original, so that the output is sample-identical.
"""
import argparse
import struct
import zlib
from pathlib import Path

import numpy as np

SAMPLE_RATE = 48000
CARRIER_FREQUENCY = 6000
BIT_RATE = 12000
PACKET_SIZE = 256

STM32F4_SECTOR_BASE_ADDRESS = [
    0x08000000, 0x08004000, 0x08008000, 0x0800C000, 0x08010000, 0x08020000,
    0x08040000, 0x08060000, 0x08080000, 0x080A0000, 0x080C0000, 0x080E0000,
]
STM32F4_BLOCK_SIZE = 16384
STM32F4_APPLICATION_START = 0x08008000


class QpskEncoder:
    def __init__(self, sample_rate=SAMPLE_RATE, carrier_frequency=CARRIER_FREQUENCY,
                 bit_rate=BIT_RATE, packet_size=PACKET_SIZE):
        period = sample_rate // carrier_frequency
        symbol_time = sample_rate // (bit_rate // 2)
        assert (symbol_time % period == 0) or (period % symbol_time == 0)
        assert sample_rate % carrier_frequency == 0
        assert sample_rate % bit_rate == 0
        self._sr = sample_rate
        self._br = bit_rate
        self._carrier_frequency = carrier_frequency
        self._sample_index = 0
        self._packet_size = packet_size

    @staticmethod
    def _upsample(x, factor):
        return np.tile(x.reshape(len(x), 1), (1, factor)).ravel()

    def _encode_qpsk(self, symbol_stream):
        ratio = self._sr // self._br * 2
        symbol_stream = np.array(symbol_stream)
        bitstream_even = 2 * self._upsample(symbol_stream % 2, ratio) - 1
        bitstream_odd = 2 * self._upsample(symbol_stream // 2, ratio) - 1
        return bitstream_even / np.sqrt(2.0), bitstream_odd / np.sqrt(2.0)

    def _modulate(self, q_mod, i_mod):
        num_samples = len(q_mod)
        t = (np.arange(0.0, num_samples) + self._sample_index) / self._sr
        self._sample_index += num_samples
        phase = 2 * np.pi * self._carrier_frequency * t
        return q_mod * np.sin(phase) + i_mod * np.cos(phase)

    def _encode(self, symbol_stream):
        return self._modulate(*self._encode_qpsk(symbol_stream))

    def _code_blank(self, duration):
        num_zeros = int(duration * self._br / 8) * 4
        return self._encode(np.zeros(num_zeros, dtype=int))

    def _code_packet(self, data):
        assert len(data) <= self._packet_size
        data = data + b'\xff' * (self._packet_size - len(data))
        crc = zlib.crc32(data) & 0xffffffff
        # 16x 0 for the PLL; 8x 21 for the edge detector; 8x 3030 for syncing.
        preamble = [0] * 8 + [0x99] * 4 + [0xcc] * 4
        crc_bytes = [crc >> 24, (crc >> 16) & 0xff, (crc >> 8) & 0xff, crc & 0xff]
        symbol_stream = []
        for byte in preamble + list(data) + crc_bytes:
            symbol_stream += [(byte >> 6) & 0x3, (byte >> 4) & 0x3, (byte >> 2) & 0x3, byte & 0x3]
        return self._encode(symbol_stream)

    def code_intro(self):
        yield np.zeros(self._sr)
        yield self._code_blank(1.0)

    def code_outro(self, duration):
        yield self._code_blank(duration)

    def code(self, data, page_size, blank_duration):
        if len(data) % page_size != 0:
            data += b'\xff' * (page_size - len(data) % page_size)
        offset, remaining, packets_written = 0, len(data), 0
        while remaining:
            size = min(remaining, self._packet_size)
            yield self._code_packet(data[offset:offset + size])
            packets_written += 1
            if packets_written == page_size // self._packet_size:
                yield self._code_blank(blank_duration)
                packets_written = 0
            remaining -= size
            offset += size


def quantize16(signal):
    """As AudioStreamWriter.quantize: clip to [-1, 1], scale, truncate."""
    return np.array(np.clip(signal, -1.0, 1.0) * 32767, dtype='<i2')


def encode_stm32f4(firmware):
    encoder = QpskEncoder()
    blocks = list(encoder.code_intro())
    for x in range(0, len(firmware), STM32F4_BLOCK_SIZE):
        address = STM32F4_APPLICATION_START + x
        pause = 3.5 if address in STM32F4_SECTOR_BASE_ADDRESS else 0.2
        for block in encoder.code(firmware[x:x + STM32F4_BLOCK_SIZE], STM32F4_BLOCK_SIZE, pause):
            if len(block):
                blocks.append(block)
    blocks += list(encoder.code_outro(5.0))
    return np.concatenate([quantize16(b) for b in blocks])


def write_wav(path, samples):
    data = samples.tobytes()
    header = (b'RIFF' + struct.pack('<L', 4 + 8 + 16 + 8 + len(data)) + b'WAVEfmt '
              + struct.pack('<LHHLLHH', 16, 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16)
              + b'data' + struct.pack('<L', len(data)))
    Path(path).write_bytes(header + data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('firmware', type=Path)
    parser.add_argument('-o', '--output', type=Path)
    args = parser.parse_args()
    output = args.output or args.firmware.with_suffix('.wav')
    write_wav(output, encode_stm32f4(args.firmware.read_bytes()))
    print(f'{output}: {len(args.firmware.read_bytes())} bytes of firmware')


if __name__ == '__main__':
    main()
