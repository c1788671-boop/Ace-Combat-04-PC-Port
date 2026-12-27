"""Checks how the afterburners are found among the game's sprites. No game data needed."""
from pathlib import Path
import re
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'flame_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'flame_test.exe'
end = re.search(r'\bEND = ([0-9.]+)', (root / 'runtime/shaders/flame.frag').read_text(encoding='utf-8')).group(1)
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                '-DFLAME_END=' + end,       # how far behind the nozzle the shader draws it, in radii
                str(root / 'tools/flame_test.c'), str(root / 'runtime/src/ps2_flame.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
