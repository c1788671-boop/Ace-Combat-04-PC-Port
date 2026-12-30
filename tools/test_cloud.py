"""Checks the clouds with volume. No game data needed."""
from pathlib import Path
import re
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]

# where it snows is worked out twice, by the shader for the picture and by ps2_cloud.c for the flakes: with the same numbers
of = {name: float(value) for name, value in re.findall(r'#define SNOW_(\w+) (-?[\d.]+)', (root / 'runtime/src/ps2_cloud.c').read_text(encoding='utf-8'))}
shader = (root / 'runtime/shaders/cloud_body.glsl').read_text(encoding='utf-8').split('// How hard it snows there')[1]
for name, pattern in (('TOP', r'SNOW_TOP = ([\d.]+)'), ('LEAN_EAST', r'SNOW_LEAN = vec2\((-?[\d.]+),'), ('LEAN_SOUTH', r'SNOW_LEAN = vec2\(-?[\d.]+, (-?[\d.]+)\)'),
                      ('SIZE', r'cloud\.snow\.xy \+ ([\d.]+) \* cloud\.map\.z'), ('LEVEL', r'SNOW_LEAN \* p\.z\), ([\d.]+)\)\.g'),
                      ('UNEVEN', r'much \+= ([\d.]+) \* \(textureLod\(noise'), ('BILLOW', r'up / ([\d.]+)\), 0\.0\)\.r'),
                      ('LEAST', r'smoothstep\(([\d.]+), [\d.]+, much\)'), ('MOST', r'smoothstep\([\d.]+, ([\d.]+), much\)')):
    found = re.findall(pattern, shader)
    if len(found) != 1 or float(found[0]) != of[name]:
        raise SystemExit(f'SNOW_{name} is {of[name]:g} in ps2_cloud.c, and {found} in cloud_body.glsl')
out = root / 'out' / 'cloud_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'cloud_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/cloud_test.c'), str(root / 'runtime/src/ps2_cloud.c'),
                str(root / 'runtime/src/ps2_sea.c'), '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
