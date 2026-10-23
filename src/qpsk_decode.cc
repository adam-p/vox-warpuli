// Decodes a QPSK firmware update WAV the way the Warps bootloader does
// (warps/bootloader/bootloader.cc), using the bootloader's own demodulator
// and packet decoder, and writes the received firmware image.
//
// Usage: qpsk_decode in.wav out.bin
//
// Exits with an error if the bootloader would report one (sync or CRC error,
// demodulator overflow), or if the transmission never ends.

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "stm_audio_bootloader/qpsk/demodulator.h"
#include "stm_audio_bootloader/qpsk/packet_decoder.h"
#include "wav_io.h"

using namespace stm_audio_bootloader;

namespace {

// Constants and procedure from warps/bootloader/bootloader.cc.
const double kSampleRate = 48000.0;
const double kModulationRate = 6000.0;
const double kBitRate = 12000.0;
const size_t kDiscardSamples = 8000;
const size_t kCodecBlockSize = 48;
const uint32_t kBlockSize = 16384;
const uint16_t kPacketsPerBlock = kBlockSize / kPacketSize;
const uint32_t kStartAddress = 0x08008000;

// While the bootloader erases and programs flash, the audio interrupt keeps
// filling the demodulator's ring buffer, which SyncCarrier() then flushes:
// those samples are lost. Typical STM32F405 timings (datasheet: sector erase
// 250 ms / 550 ms / 1.1 s for 16 / 64 / 128 KB sectors, word programming
// 16 us). The encoder's pause after each block must outlast them, and the
// decoder ends the transmission after 20000 blank symbols (3.33 s), so the
// skipped time matters.
double FlashWriteSeconds(uint32_t address) {
  double erase = 0.0;
  if (address == 0x08000000 || address == 0x08004000 || address == 0x08008000 ||
      address == 0x0800C000) {
    erase = 0.25;
  } else if (address == 0x08010000) {
    erase = 0.55;
  } else if (address >= 0x08020000 && (address - 0x08020000) % 0x20000 == 0) {
    erase = 1.1;
  }
  return erase + kBlockSize / 4.0 * 16e-6;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: qpsk_decode in.wav out.bin\n");
    return 2;
  }
  try {
    std::vector<float> wav = ReadWavMono16(argv[1], 48000);
    PacketDecoder decoder;
    Demodulator demodulator;
    decoder.Init(20000);
    demodulator.Init(kModulationRate / kSampleRate * 4294967296.0,
                     kSampleRate / kModulationRate, 2.0 * kSampleRate / kBitRate);
    demodulator.SyncCarrier(true);
    decoder.Reset();

    std::vector<uint8_t> image;
    std::vector<uint8_t> block(kBlockSize);
    uint16_t packet_index = 0;
    uint32_t address = kStartAddress;
    bool done = false;
    size_t start = kDiscardSamples;
    for (; start < wav.size() && !done; start += kCodecBlockSize) {
      // Audio interrupt: 16-bit sample to the 12-bit unsigned value the
      // bootloader pushes (unity input gain).
      for (size_t i = start; i < std::min(start + kCodecBlockSize, wav.size()); ++i) {
        int32_t sample = static_cast<int32_t>(wav[i] * 32768.0f);
        demodulator.PushSample(static_cast<int16_t>((sample >> 4) + 2048));
      }
      // Main loop.
      if (demodulator.state() == DEMODULATOR_STATE_OVERFLOW) {
        throw std::runtime_error("demodulator overflow");
      }
      demodulator.ProcessAtLeast(32);
      while (demodulator.available() && !done) {
        switch (decoder.ProcessSymbol(demodulator.NextSymbol())) {
          case PACKET_DECODER_STATE_OK:
            memcpy(&block[(packet_index % kPacketsPerBlock) * kPacketSize],
                   decoder.packet_data(), kPacketSize);
            ++packet_index;
            if ((packet_index % kPacketsPerBlock) == 0) {
              image.insert(image.end(), block.begin(), block.end());
              start += static_cast<size_t>(FlashWriteSeconds(address) * kSampleRate);
              address += kBlockSize;
              decoder.Reset();
              demodulator.SyncCarrier(false);
            } else {
              decoder.Reset();
              demodulator.SyncDecision();
            }
            break;
          case PACKET_DECODER_STATE_ERROR_SYNC:
            throw std::runtime_error("sync error after " + std::to_string(packet_index) + " packets");
          case PACKET_DECODER_STATE_ERROR_CRC:
            throw std::runtime_error("CRC error after " + std::to_string(packet_index) + " packets");
          case PACKET_DECODER_STATE_END_OF_TRANSMISSION:
            done = true;
            break;
          default:
            break;
        }
      }
    }
    if (!done) throw std::runtime_error("no end of transmission");
    FILE* fp = fopen(argv[2], "wb");
    if (!fp) throw std::runtime_error(std::string("cannot write ") + argv[2]);
    fwrite(image.data(), 1, image.size(), fp);
    fclose(fp);
    printf("%s: %zu packets, %zu bytes\n", argv[2], size_t(packet_index), image.size());
  } catch (const std::exception& e) {
    fprintf(stderr, "qpsk_decode: %s\n", e.what());
    return 1;
  }
  return 0;
}
