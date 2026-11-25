"""Removes tests 6 and 7 (the formant leveler's 5 ms limit, the consonant crossfade) and the
formant diagnostics from patch.py: neither touched the cause (the formant filter's two resonators
falling between a sparse carrier's partials)."""
from pathlib import Path

HERE = Path(__file__).resolve().parent
p = HERE / 'patch.py'
s = p.read_text()

# The formant_filter.h patch block: back to copying it unchanged.
start = s.index("patched('formant_filter.h', [\n")
end = s.index("])\n", start) + len("])\n")
s = s[:start] + s[end:]
s = s.replace("# lpc_vocoder.h includes these from beside itself: log2.h copied unchanged.\n(OUT / 'log2.h').write_bytes((FORK / 'log2.h').read_bytes())\n",
              "# lpc_vocoder.h includes these from beside itself: copied unchanged.\nfor name in ('formant_filter.h', 'log2.h'):\n    (OUT / name).write_bytes((FORK / name).read_bytes())\n")

# The consonant crossfade in lpc_vocoder.h.
start = s.index("    ('''      if (s.formant_filter) voice = formant_filter_.Process(e * modulator_gain, voice);\n")
end = s.index("'''),\n", s.index("'''),\n", start) + 1) + len("'''),\n")
s = s[:start] + s[end:]

s = s.replace(";formant leveler:as now,catches rises;formant consonants:resonators (as now),the vocoder voice", "")
s = s.replace("; 6 formant\nleveler (the formant filter zone's: as now, or never more than 6 dB over the ratio of the voice's\nto the resonators' power over 5 ms, against spikes when a formant lands on a strong partial).", ".")

a = s[s.index("    '  X(fm_index, modulator.fm_index_) \\\\\\n'"):s.index("    '  X(v_gain_before, modulator.vocoder_.previous_.gain)\\n',\n") + len("    '  X(v_gain_before, modulator.vocoder_.previous_.gain)\\n',\n")]
s = s.replace(a, "    '  X(fm_index, modulator.fm_index_)\\n',\n")
p.write_text(s)
for word in ('fast_formant_power_', 'web_tests[6]', 'web_tests[7]', 'f_leveler', 'formant consonants'):
    assert word not in s, word
print('ok')
