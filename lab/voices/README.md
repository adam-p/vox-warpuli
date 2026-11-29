# Voices

The simulator's built-in voices (`tools/build_web.py`), 32 kHz mono 16-bit FLAC (lossless).

`vocadito_set.flac`: four excerpts of solo singing from the vocadito dataset, joined with 1 s of silence between them and resampled from 44.1 kHz to 32 kHz (the module's rate): tracks 37 ("Aloha ʻoe", from 0:00), 12 ("Love Me Tender", from 0:40), 2 (a Spanish song, from 0:56) and 1 (a Tagalog song, lower, from 1:32). `vocadito_set_parts.json` gives each excerpt's track, start and length in seconds.

vocadito: R. M. Bittner, K. Pasalo, J. J. Bosch, G. Meseguer-Brocal and D. Rubinstein, "vocadito: A dataset of solo vocals with f0, note, and lyric annotations", 2021, https://zenodo.org/records/5578807. Licensed under the Creative Commons Attribution 4.0 International licence (CC BY 4.0, https://creativecommons.org/licenses/by/4.0/). The excerpts here are changed as described above.

The other five are Adam Pritchard's own recordings, resampled to 32 kHz mono (`tools/render_set.py`):

- `fortuneteller.flac`: speech, 28 s.
- `flat.flac`: one pitch held, 17 s.
- `dynamic.flac`: the pitch moved all over, about two octaves, 34 s.
- `happy_birthday.flac`: Happy Birthday, sung along with a guide in E♭ major, 42 s.
- `tobe.flac`: Hamlet's "To be or not to be", up to "with a bare bodkin", spoken in a low voice, 77 s.

`happy_birthday` and `tobe`, recorded on a Zoom recorder in a room with more background noise than the others, are cleaned with `tools/clean_voice.py` (a 50 Hz high-pass for the rumble, and a downward expander for the pauses, set from each recording's own noise floor); vocoded, the background came through as murmuring buzz between the words.
