// Mono 16-bit PCM WAV reading and writing.

#ifndef VOCODER_LAB_WAV_IO_H_
#define VOCODER_LAB_WAV_IO_H_

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

// Reads a mono 16-bit PCM WAV. Throws if the file is missing, is not mono
// 16-bit PCM, or does not have the expected sample rate.
inline std::vector<float> ReadWavMono16(const std::string& path,
                                        uint32_t expected_sample_rate) {
  FILE* fp = fopen(path.c_str(), "rb");
  if (!fp) throw std::runtime_error("cannot open " + path);
  char riff[12];
  if (fread(riff, 1, 12, fp) != 12 || memcmp(riff, "RIFF", 4) ||
      memcmp(riff + 8, "WAVE", 4)) {
    fclose(fp);
    throw std::runtime_error(path + " is not a WAV file");
  }
  uint16_t format = 0, channels = 0, bits = 0;
  uint32_t sample_rate = 0;
  std::vector<float> samples;
  bool have_format = false, have_data = false;
  char id[4];
  uint32_t size;
  while (!have_data && fread(id, 1, 4, fp) == 4 && fread(&size, 4, 1, fp) == 1) {
    if (!memcmp(id, "fmt ", 4)) {
      std::vector<uint8_t> fmt(size + (size & 1));
      if (size < 16 || fread(fmt.data(), 1, fmt.size(), fp) != fmt.size()) break;
      memcpy(&format, &fmt[0], 2);
      memcpy(&channels, &fmt[2], 2);
      memcpy(&sample_rate, &fmt[4], 4);
      memcpy(&bits, &fmt[14], 2);
      // WAVE_FORMAT_EXTENSIBLE: the actual format is the first two bytes of
      // the sub-format GUID (ffmpeg writes this above 48 kHz).
      const uint16_t kExtensible = 0xFFFE;
      if (format == kExtensible && size >= 40) memcpy(&format, &fmt[24], 2);
      have_format = true;
    } else if (!memcmp(id, "data", 4)) {
      std::vector<int16_t> pcm(size / 2);
      size_t n = fread(pcm.data(), 2, pcm.size(), fp);
      samples.resize(n);
      for (size_t i = 0; i < n; ++i) samples[i] = pcm[i] / 32768.0f;
      have_data = true;
    } else {
      fseek(fp, size + (size & 1), SEEK_CUR);
    }
  }
  fclose(fp);
  if (!have_format || !have_data) {
    throw std::runtime_error(path + ": missing fmt or data chunk");
  }
  if (format != 1 || channels != 1 || bits != 16) {
    throw std::runtime_error(path + ": expected mono 16-bit PCM");
  }
  if (sample_rate != expected_sample_rate) {
    throw std::runtime_error(path + ": expected " +
                             std::to_string(expected_sample_rate) + " Hz, got " +
                             std::to_string(sample_rate) + " Hz");
  }
  return samples;
}

inline void WriteWavMono16(const std::string& path, const std::vector<float>& x,
                           uint32_t sample_rate) {
  FILE* fp = fopen(path.c_str(), "wb");
  if (!fp) throw std::runtime_error("cannot write " + path);
  uint32_t data_size = static_cast<uint32_t>(x.size() * 2);
  uint32_t riff_size = 36 + data_size, fmt_size = 16;
  uint32_t byte_rate = sample_rate * 2;
  uint16_t format = 1, channels = 1, block_align = 2, bits = 16;
  fwrite("RIFF", 1, 4, fp);
  fwrite(&riff_size, 4, 1, fp);
  fwrite("WAVEfmt ", 1, 8, fp);
  fwrite(&fmt_size, 4, 1, fp);
  fwrite(&format, 2, 1, fp);
  fwrite(&channels, 2, 1, fp);
  fwrite(&sample_rate, 4, 1, fp);
  fwrite(&byte_rate, 4, 1, fp);
  fwrite(&block_align, 2, 1, fp);
  fwrite(&bits, 2, 1, fp);
  fwrite("data", 1, 4, fp);
  fwrite(&data_size, 4, 1, fp);
  for (float s : x) {
    float clipped = s < -1.0f ? -1.0f : (s > 0.99997f ? 0.99997f : s);
    int16_t v = static_cast<int16_t>(clipped * 32767.0f);
    fwrite(&v, 2, 1, fp);
  }
  fclose(fp);
}

#endif  // VOCODER_LAB_WAV_IO_H_
