// A hash of the vocoder's output (Bribeluge's dsp/vocoder/vocoder.cpp) for every zone, carrier, Timbre and Formant,
// to compare two builds: see test_hash.sh. And (freeze) the module's freeze switch and knob.
#include "dsp/vocoder/vocoder.cpp"
#include <cstdio>
#include <vector>
#include "wav_io.h"
using namespace deluge::dsp::vocoder;
static void* hostAllocate(size_t bytes, bool) { return calloc(1, bytes + 64); }
static void hostFree(void* memory) { free(memory); }
static uint32_t zeroClock() { return 0; }
struct Hash { uint64_t h = 1469598103934665603ull; float peak = 0;
  void add(int32_t x) { h = (h ^ uint32_t(x)) * 1099511628211ull; peak = std::max(peak, std::abs(float(x))); } };
int main(int argc, char** argv) {
	const std::vector<float> voice = ReadWavMono16(argv[1], 48000);
	const int model = atoi(argv[2]);
	const size_t length = std::min<size_t>(voice.size(), 44100 * 8);
	for (int carrier = 0; carrier < 5; ++carrier)
	for (int timbre : {0, 8, 25, 42, 50})
	for (int formant : {25, 4, 46}) {
		seedRandom(1);
		Engine* engine = Engine::make(hostAllocate, hostFree, false, zeroClock);
		Settings settings;
		settings.model = static_cast<Model>(model);
		settings.carrier = static_cast<Carrier>(carrier);
		settings.timbre = timbre; settings.formant = formant; settings.voiceGain = 10;
		float phases[3] = {};
		const float hz[3] = {130.8f, 164.8f, 196.0f};
		int32_t v[32], c[32], o[32];
		uint32_t seed = 1;
		Hash hash;
		for (size_t pos = 0; pos + 32 <= length;) {
			if (pos > length * 3 / 4) { settings.timbre = 50 - timbre; settings.formant = 30; settings.follow = !Settings{}.follow; settings.pitch = -5; }
			seed = seed * 1664525u + 1013904223u;
			const size_t n = 4 * (1 + (seed >> 24) % 8);
			for (size_t i = 0; i < n; ++i) {
				float sum = 0;
				for (int k = 0; k < 3; ++k) { phases[k] += hz[k] / 44100.0f; if (phases[k] >= 1.0f) phases[k] -= 1.0f; sum += 2.0f * phases[k] - 1.0f; }
				v[i] = static_cast<int32_t>(voice[pos + i] * 0.3f * 2147483520.0f);
				c[i] = static_cast<int32_t>(sum * 0.12f * (1 << kSynthFullScaleBits));
			}
			engine->process(settings, v, kInputFullScaleBits, c, o, carrier == 0 ? kSynthFullScaleBits : kAudioTrackFullScaleBits, n);
			for (size_t i = 0; i < n; ++i) hash.add(o[i]);
			pos += n;
		}
		Engine::destroy(engine);
		printf("m%d c%d t%d f%d %016llx %.1f dB\n", model, carrier, timbre, formant, (unsigned long long)hash.h, 20 * log10f(hash.peak / 2147483648.0f + 1e-9f));
	}
	// The module's freeze, on Modulator itself
	for (int shape : {warps::CARRIER_SHAPE_EXTERNAL, warps::CARRIER_SHAPE_SAW, warps::CARRIER_SHAPE_SWARM})
	for (bool knob : {false, true})
	for (float variation : {0.0f, 0.5f, 0.9f}) {
		seedRandom(1);
		auto* cv = new (calloc(1, sizeof(warps::ChannelVocoder))) warps::ChannelVocoder();
		auto* ch = new (calloc(1, sizeof(warps::Chords))) warps::Chords();
		auto* m = new (calloc(1, sizeof(warps::Modulator))) warps::Modulator();
		m->Init(32000.0f, cv, ch);
		Settings settings; settings.model = static_cast<Model>(model);
		warps::ShortFrame in[20], out[20];
		Hash hash; float phase = 0;
		for (size_t pos = 0; pos + 20 <= length; pos += 20) {
			warps::Parameters p = warpsParameters(settings, 3.0f);
			const bool on = pos > length / 3 && pos < length * 2 / 3;
			p.carrier_shape = static_cast<decltype(p.carrier_shape)>(shape); p.variation = variation; p.follow = true;
			p.freeze = on && knob; p.freeze_switch = on && !knob; p.freeze_position = float(pos) / length;
			*m->mutable_parameters() = p;
			for (int i = 0; i < 20; ++i) { phase += 110.0f / 32000; if (phase >= 1) phase -= 1;
				in[i].l = int16_t((2 * phase - 1) * 8000); in[i].r = int16_t(voice[pos + i] * 10000); }
			m->Process(in, out, 20);
			if (m->analysis_pending()) m->AnalyzeStep();
			for (int i = 0; i < 20; ++i) { hash.add(out[i].l * 65536); hash.add(out[i].r); }
		}
		printf("m%d freeze shape%d knob%d v%.1f %016llx %.1f dB\n", model, shape, knob, variation, (unsigned long long)hash.h, 20 * log10f(hash.peak / 2147483648.0f + 1e-9f));
		free(m); free(ch); free(cv);
	}
}
