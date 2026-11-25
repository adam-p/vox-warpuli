from pathlib import Path

HERE = Path(__file__).resolve().parent
p = HERE / 'warps/dsp/hold_timbre_prototype.h'
s = p.read_bytes().decode()
reps = [
    # Sub octave: the square's power added to the saw's, taken back out.
    ("    const float sub = kSawRms * Test(T_SUB);\n",
     "    const float sub = kSawRms * Test(T_SUB);\n"
     "    const float sub_makeup = 1.0f / sqrtf(1.0f + Test(T_SUB) * Test(T_SUB));\n"),
    ("      out[i] = lp_ * makeup_;\n", "      out[i] = lp_ * makeup_ * sub_makeup;\n"),
    # Pulse width makeup, in proportion to the pulse's share.
    ("    makeup_ = Makeup(kSyncMakeup, Test(T_SYNC));\n",
     "    makeup_ = Makeup(kSyncMakeup, Test(T_SYNC)) *\n"
     "        powf(Makeup(kPulseWidthMakeup, Test(T_PULSE_WIDTH)), m);\n"),
    ("const float kSyncMakeup[5]", "const float kPulseWidthMakeup[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };  // At saw to pulse 1.\nconst float kSyncMakeup[5]"),
    # Fry: every other period at (1 - 0.85 fry), its power taken back out.
    ("        if (period_count_ & 1) g *= 1.0f - 0.85f * fry;\n",
     "        if (period_count_ & 1) g *= 1.0f - 0.85f * fry;\n        g *= fry_makeup;\n"),
    ("    const float breath_makeup = Makeup(kBreathMakeup, breath);\n",
     "    const float breath_makeup = Makeup(kBreathMakeup, breath);\n"
     "    const float quiet = 1.0f - 0.85f * fry;\n"
     "    const float fry_makeup = 1.0f / sqrtf(0.5f * (1.0f + quiet * quiet));\n"),
    # String defaults: longer and brighter.
    ("  0.0f, 0.0f, 0.0f, 0.5f, 0.8f,\n};", "  0.0f, 0.0f, 0.0f, 0.7f, 0.9f,\n};"),
]
for a, b in reps:
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)
p.write_bytes(s.encode())

p = HERE / 'patch.py'
s = p.read_bytes().decode()
for a, b in [("    (None, 'string decay', 0.5),", "    (None, 'string decay', 0.7),"),
             ("    (None, 'string brightness', 0.8),", "    (None, 'string brightness', 0.9),")]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
p.write_bytes(s.encode())

p = HERE / 'calibrate.py'
s = p.read_bytes().decode()
a = "    ('kSyncMakeup', 'saw', 2, GRID, []),\n"
assert s.count(a) == 1
s = s.replace(a, "    ('kPulseWidthMakeup', 'saw', 1, GRID, [(0, 1)]),\n" + a)
p.write_bytes(s.encode())
print('edit ok')
