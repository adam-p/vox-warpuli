"""Builds the GitHub Pages site into docs/ (served from main's /docs).

  uv run tools/build_site.py

docs/ is generated: edit the sources and run this again.

- docs/index.html: the cheatsheet, from site/cheatsheet.html.
- docs/primer/index.html: Voice, Taken Apart, from site/primer/page.html with
  site/primer/dsp.js in place of its /*__DSP__*/ (dsp.js also runs in Node:
  site/primer/test.js).
- docs/simulator/: the browser simulator, from tools/build_web.py (Emscripten).
  The page names the commit it was built from, "+changes" if the working tree
  differs from it, so build from a committed tree.

Each source is a page's content as a claude.ai artifact takes it, without
<html>, <head> or <body>: its leading <title>, <meta>, <link> and <style>
elements go into the <head> of a wrapper that adds the artifact's base styles
(which the pages rely on, [hidden] above all) and a bar of links between the
three pages. Before them come the site's shared fonts and colours,
site/head.html (the simulator's own build puts them in its page).
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / 'site'
DOCS = ROOT.parent / 'docs'
GITHUB = 'https://github.com/adam-p/vox-warpuli'

# The page's directory under docs/, and its name in the bar.
PAGES = [('', 'Cheatsheet'), ('primer/', 'Primer'), ('simulator/', 'Simulator')]

# A claude.ai artifact's base styles.
BASE_STYLE = (
    ':root{color-scheme:light;box-sizing:border-box;'
    'padding-top:env(safe-area-inset-top,0px);padding-bottom:env(safe-area-inset-bottom,0px)}'
    'html{scroll-padding-top:env(safe-area-inset-top,0px)}'
    'body{margin:0;padding:0;font:14px -apple-system,BlinkMacSystemFont,sans-serif;background:#fff;color:#000}'
    'img{max-width:100%}'
    '[hidden]:not([hidden=until-found i]){display:none!important}'
)
# The bar, in the site's colours (site/head.html).
NAV_STYLE = (
    '.site-nav{display:flex;flex-wrap:wrap;align-items:baseline;gap:4px 20px;max-width:1072px;'
    'margin:0 auto;padding:10px 16px;box-sizing:border-box;color:var(--ink);'
    'font:500 15px/1.4 var(--font-body)}'
    '.site-nav b{font:700 18px/1 var(--font-display);letter-spacing:.04em;text-transform:uppercase}'
    '.site-nav a{color:var(--muted);text-decoration:none}'
    '.site-nav a:hover{color:var(--ink);text-decoration:underline}'
    '.site-nav a[aria-current=page]{color:var(--ink);text-decoration:underline 2px var(--accent-fill);'
    'text-underline-offset:5px}'
    '.site-nav .site-nav-end{margin-left:auto}'
)
HEAD_ELEMENT = re.compile(
    r'\s*(<title>.*?</title>|<meta\b[^>]*>|<link\b[^>]*>|<style>.*?</style>)', re.S)


def nav(current):
    depth = current.count('/')
    up = '../' * depth
    links = [f'<a href="{up + path or "./"}"{" aria-current=page" if path == current else ""}>{name}</a>'
             for path, name in PAGES]
    return (f'<nav class="site-nav" aria-label="vox-warpuli"><b>vox-warpuli</b>{"".join(links)}'
            f'<a class="site-nav-end" href="{GITHUB}">GitHub</a></nav>\n')


def wrap(content, current):
    head = []
    while m := HEAD_ELEMENT.match(content):
        if 'name="claude:' not in m.group(1):
            head.append(m.group(1))
        content = content[m.end():]
    return ('<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
            '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n'
            '<link rel="icon" href="data:,">\n'
            f'<style>{BASE_STYLE}{NAV_STYLE}</style>\n'
            + '\n'.join(head) + '\n</head>\n<body>\n' + nav(current)
            + content.lstrip('\n').rstrip('\n') + '\n</body>\n</html>\n')


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode('utf-8'))


def main():
    # Emptied rather than removed, so that a server serving it can stay.
    DOCS.mkdir(exist_ok=True)
    for child in DOCS.iterdir():
        shutil.rmtree(child) if child.is_dir() else child.unlink()
    (DOCS / '.nojekyll').write_bytes(b'')

    site_head = (SITE / 'head.html').read_text(encoding='utf-8')
    write(DOCS / 'index.html', wrap(site_head + (SITE / 'cheatsheet.html').read_text(encoding='utf-8'), ''))

    page = (SITE / 'primer' / 'page.html').read_text(encoding='utf-8')
    dsp = (SITE / 'primer' / 'dsp.js').read_text(encoding='utf-8').rstrip('\n').split('\n')
    assert dsp[-1].startswith("if (typeof module !== 'undefined') module.exports"), dsp[-1]
    assert page.count('/*__DSP__*/') == 1
    page = page.replace('/*__DSP__*/', '\n'.join(dsp[:-1]) + '\n')
    write(DOCS / 'primer' / 'index.html', wrap(site_head + page, 'primer/'))

    simulator = DOCS / 'simulator'
    subprocess.run([sys.executable, str(ROOT / 'tools' / 'build_web.py'), '--out', str(simulator)], check=True)
    index = simulator / 'index.html'
    write(index, wrap(index.read_text(encoding='utf-8'), 'simulator/'))
    print(f'built {DOCS}')


if __name__ == '__main__':
    main()
