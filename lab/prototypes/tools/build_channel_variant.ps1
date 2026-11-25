$ErrorActionPreference = 'Continue'
$s = 'C:\Users\Adam\AppData\Local\Temp\claude\6f0e73b587e1b962\2aeca502-4cf1-4a2a-99c1-25aad5a198b6\scratchpad'
$lab = 'D:\Code-Misc\eurorack-firmware\vocoder-lab'
$v = "$s\variant_channel_timbre"
Set-Location $v
python patch.py
Set-Location $lab
uv run tools/build_web.py --variant $v --out "$v\build" --title "Channel Timbre" 2>&1 | Select-Object -Last 8
python "$v\page.py" "$v\build"
uv run --with scipy python "$s\channel_check.py" 2>&1
