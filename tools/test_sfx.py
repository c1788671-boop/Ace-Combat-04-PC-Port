"""Checks the modern sound effects. No game data or sound card needed."""
from pathlib import Path
import re
import struct
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'sfx_test'
out.mkdir(parents=True, exist_ok=True)

# every sound the player looks for is there, in the form SDL reads
names = re.search(r'role_name\[SFX_ROLES\] = \{(.*?)\};', (root / 'runtime/src/ps2_sfx.c').read_text(), re.S).group(1)
files = {p.stem: p for p in (root / 'runtime/sounds').glob('*.wav')}
used = set()
for name in filter(None, re.findall(r'"([^"]*)"', names)):
    found = [f for f in files if re.fullmatch(re.escape(name) + (r'\d+' if name.endswith('-') else ''), f)]
    assert found, 'runtime/sounds has no ' + name
    used.update(found)
assert used == set(files), sorted(set(files) - used)
for path in files.values():
    riff = path.read_bytes()
    assert riff[:4] == b'RIFF' and riff[8:16] == b'WAVEfmt ', path
    kind, channels, rate = struct.unpack_from('<HHI', riff, 20)
    assert (kind, rate) == (2, 48000) and channels in (1, 2), path
    # the true length is noted, as the last packed block is filled up with silence
    fact = riff.find(b'fact')
    align, per_block = struct.unpack_from('<H', riff, 32)[0], struct.unpack_from('<H', riff, 38)[0]
    data = riff.find(b'data', 40)
    whole = struct.unpack_from('<I', riff, data + 4)[0] // align * per_block
    length = struct.unpack_from('<I', riff, fact + 8)[0]
    assert fact > 0 and whole - per_block < length <= whole, path
    if path.stem == 'loop-gun':
        beat = int(re.search(r'#define BEAT (\d+)u', (root / 'runtime/src/ps2_sfx.c').read_text()).group(1))
        assert length % beat == 0, 'the shots of the cannon must meet at the ends of its loop'
print(len(files), 'recordings found')

compiler, env = compiler_environment()
exe = out / 'sfx_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/sfx_test.c'), str(root / 'runtime/src/ps2_sfx.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
