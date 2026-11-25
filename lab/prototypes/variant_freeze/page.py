"""The built page and worklet for the freeze prototype: the knob layout of the fork's
working tree (freeze from 0.995, zones up to 0.99), the Freeze control, and the
button's gestures. Argument: the build's directory."""
import sys
from pathlib import Path


def patch(path, pairs):
    s = path.read_bytes().decode('utf-8')
    for old, new in pairs:
        assert s.count(old) == 1, old
        s = s.replace(old, new)
    path.write_bytes(s.encode('utf-8'))


root = Path(sys.argv[1])
patch(root / 'index.html', [
    ('const kZoneWidth = 0.97 / 6;', 'const kZoneWidth = 0.99 / 6;'),
    ("{name: 'freeze', start: 0.98, end: 1}", "{name: 'freeze', start: 0.995, end: 1}"),
    ('(x >= 0.97 ? kZones[5] : kZones[4])', '(x >= 0.99 ? kZones[5] : kZones[4])'),
    ('`freeze (knob at 0.98 or more)`', '`freeze (knob at 0.995 or more)`'),
    ('six equal zones below 0.97, then freeze from 0.98 (your voice held: one pulse of its last loud voiced window, repeated at the pitch through that window\'s vowel). Within a zone, the position is the formant shift: an octave down at the zone\'s start, none at its centre, an octave up at its end. Tap a zone above for its centre.',
     'six equal zones below 0.99, then the knob\'s own freeze from 0.995 (for comparing: Knob freeze under Test). Within a zone, the position is the formant shift: an octave down at the zone\'s start, none at its centre, an octave up at its end. With the freeze switch on, the position in the zone (and the Algorithm CV) is instead the place in the held voice, from the oldest to the newest; the zone keeps its carrier and its Timbre. Tap a zone above for its centre.'),
    ('button: tap for the next carrier, saw → swarm → noise → external (silent: input 1 unpatched); hold 1 s and let go: the pitch follows your voice, or Level 1 again (the small LED dims while following and no pitch is heard); hold 3 s: calibration',
     'button: tap for the freeze switch (the main LED pulses while on); double-tap: the pitch follows your voice, or Level 1 again (the small LED dims while following and no pitch is heard); hold 1 s: the next carrier, saw → swarm → noise → external (silent: input 1 unpatched); hold 3 s: calibration'),
    ('aria-label="Button: next carrier shape"', 'aria-label="Button: tap to freeze, double-tap for pitch, hold for the next carrier"'),
    ('<span>pitch</span><div class="options" id="pitch-options"></div>',
     '<span>pitch</span><div class="options" id="pitch-options"></div>\n      <span>freeze</span><div class="options" id="freeze-options"></div>'),
    ("choices('pitch-options', [['Level 1', 0], ['your voice', 1]], 'follow', () => d.follow);",
     "choices('pitch-options', [['Level 1', 0], ['your voice', 1]], 'follow', () => d.follow);\n  choices('freeze-options', [['off', 0], ['on', 1]], 'freeze', () => d.freeze_switch);"),
    ('knobs[2].value.textContent = `${signed(d.formant_octaves, 2)} oct`;',
     "knobs[2].value.textContent = d.freeze_switch && !d.freeze && kModels[d.voice_model] !== 'channel vocoder' ? `at ${d.scan_position.toFixed(2)}` : `${signed(d.formant_octaves, 2)} oct`;"),
    ("$('a-freeze').innerHTML = !d.freeze ? `<span class=\"off-value\">off</span>`",
     "$('a-freeze').innerHTML = d.freeze_switch && !d.freeze ? `<span class=\"on-value\">switch on</span> · place ${d.scan_position.toFixed(3)} in ${(d.scan_frames * 0.008).toFixed(1)} s kept · wander ${d.scan_wander_amount.toFixed(2)}`\n      : !d.freeze ? `<span class=\"off-value\">off</span>`"),
    ('`carrier: ${kCarriers[d.carrier_shape]}, pitch: ${d.follow ? \'follows the voice\' : \'Level 1\'}`',
     '`carrier: ${kCarriers[d.carrier_shape]}, pitch: ${d.follow ? \'follows the voice\' : \'Level 1\'}, freeze switch: ${d.freeze_switch ? \'on\' : \'off\'}`'),
])
patch(root / 'worklet.js', [
    ("      case 'follow': x.warps_set_follow(message.value); break;\n",
     "      case 'follow': x.warps_set_follow(message.value); break;\n      case 'freeze': x.warps_set_freeze(message.value); break;\n"),
])
print('page ok')
