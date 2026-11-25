"""The built page for the formant filter ends prototype: the help text says what the test
controls do, the page opens in the formant filter zone at the pretty end, and two buttons load
the firmware's amounts for an end (read from the fork's modulator.cc) into the sliders. Argument:
the build's directory."""
import re
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
modulator = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp/modulator.cc').read_text(encoding='utf-8')


def amounts(name):
    body = re.search(name + r'\[FORMANT_EFFECT_LAST\] = \{([^}]*)\}', modulator).group(1)
    values = [float(v.strip().rstrip('f')) for v in body.split(',') if v.strip()]
    assert len(values) == 11, values
    return values


def digital(name, scale):
    return round(float(re.search(name + r' = ([0-9.]+)f', modulator).group(1)) / scale, 3)


dirty_digital = [digital('kFormantDirtyStutter', 0.85), digital('kFormantDirtyCarrierRate', 0.8333),
                 digital('kFormantDirtyOutputRate', 0.7)]


help_text = (
    "PROTOTYPE: the sliders under Test set one end\u2019s amount of each effect. The dirty end and pretty end buttons load the firmware\u2019s amounts for that end into the sliders, "
    "including its choir sliders, and move Timbre to that end (0.046 or 0.954); from then on the sliders edit that end, and the other end stays as the firmware has it. "
    "The level trim at each end stays as tuned for the firmware\u2019s amounts. "
    "The three choir sliders add the Choir zone\u2019s digital effect at the end being edited, rising as the other effects do: its stutter, the carrier\u2019s sample rate and the output\u2019s; 1 is the depth the Choir reaches at the ends of its knob, 0 is off. "
    "As the firmware otherwise: "
)
load_buttons = """        box.append(input, value);
      }
    });
    // The prototype's: the firmware's amounts for an end into the sliders. The
    // option row (the last test control) says which end they edit.
    const sliders = box.querySelectorAll('input[type=range]');
    const sideRow = box.querySelector('.options');
    sideRow.hidden = sideRow.previousElementSibling.hidden = true;
    const loadLabel = document.createElement('span');
    loadLabel.textContent = 'load the firmware\\u2019s';
    const loadRow = document.createElement('div');
    loadRow.className = 'options';
    [['dirty end', 0.046, DIRTY, 1], ['pretty end', 0.954, PRETTY, 0]].forEach(([name, timbre, values, side]) => {
      const b = document.createElement('button');
      b.textContent = name;
      b.setAttribute('aria-pressed', String(side === 0));
      b.addEventListener('click', () => {
        loadRow.querySelectorAll('button').forEach((other) => other.setAttribute('aria-pressed', String(other === b)));
        sideRow.querySelectorAll('button')[side].click();
        sliders.forEach((slider, i) => {
          slider.value = i < values.length ? values[i] : 0;
          slider.dispatchEvent(new Event('input'));
        });
        setPot(3, timbre);
      });
      loadRow.appendChild(b);
    });
    box.prepend(loadLabel, loadRow);
  }
""".replace('DIRTY', str(amounts('kFormantDirty') + dirty_digital)).replace('PRETTY', str(amounts('kFormantPretty')))
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.954]"""),
    ("""        box.append(input, value);
      }
    });
  }
""", load_buttons),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
