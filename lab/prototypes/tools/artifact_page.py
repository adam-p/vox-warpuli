"""A built simulator page made into a whole document for a claude.ai artifact.

The page (web/index.html, as tools/build_web.py builds it) is written as a fragment that
relies on the artifact host's base styles, [hidden] above all (the start overlay's own
display beats the browser's), and the host adds them only to a fragment; an artifact now
wants a whole document. So it is wrapped as tools/build_site.py wraps the site's pages, with
those styles, a charset and a viewport, without the site's bar, and with the artifact's
search description after the title. With wav, the built-in voices become WAV (lossless, as
the FLAC holds them), as the artifact server does not serve .flac files.
"""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from build_site import BASE_STYLE, HEAD_ELEMENT  # noqa: E402


def as_artifact(root, s, search, wav):
    """root: the build's directory; s: its index.html's text. Returns the new text."""
    head = []
    while m := HEAD_ELEMENT.match(s):
        head.append(m.group(1))
        s = s[m.end():]
    assert head[0].startswith('<title>'), head[0][:40]
    s = ('<!DOCTYPE html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n' + head[0] + '\n'
         f'<meta name="claude:search" content="{search}">\n'
         '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n'
         '<link rel="icon" href="data:,">\n'
         f'<style>{BASE_STYLE}</style>\n' + '\n'.join(head[1:]) + '\n</head>\n<body>\n'
         + s.strip('\n') + '\n</body>\n</html>\n')
    if wav:
        for flac in sorted((Path(root) / 'voices').glob('*.flac')):
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(flac), '-c:a', 'pcm_s16le',
                            str(flac.with_suffix('.wav'))], check=True)
            flac.unlink()
        assert s.count('.flac`') == 1 and s.count('.flac"') == 6, (s.count('.flac`'), s.count('.flac"'))
        s = s.replace('.flac`', '.wav`').replace('.flac"', '.wav"')
    return s
