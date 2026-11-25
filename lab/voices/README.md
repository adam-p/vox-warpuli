# Voices

`vocadito_set.wav`: four excerpts of solo singing from the vocadito dataset, joined with 1 s of silence between them and resampled from 44.1 kHz to 32 kHz (the module's rate): tracks 37 ("Aloha ʻoe", from 0:00), 12 ("Love Me Tender", from 0:40), 2 (a Spanish song, from 0:56) and 1 (a Tagalog song, lower, from 1:32). `vocadito_set_parts.json` gives each excerpt's track, start and length in seconds.

vocadito: R. M. Bittner, K. Pasalo, J. J. Bosch, G. Meseguer-Brocal and D. Rubinstein, "vocadito: A dataset of solo vocals with f0, note, and lyric annotations", 2021, https://zenodo.org/records/5578807. Licensed under the Creative Commons Attribution 4.0 International licence (CC BY 4.0, https://creativecommons.org/licenses/by/4.0/). The excerpts here are changed as described above.

The simulator's other built-in voices are Adam's own recordings, which stay out of the repository: `tools/build_web.py` takes them from `renders/` when they are there and leaves them out otherwise.
