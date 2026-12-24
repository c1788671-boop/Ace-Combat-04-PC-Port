"""Checks the light on aircraft. No game data needed."""
from pathlib import Path
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'craft_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'craft_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/craft_test.c'), str(root / 'runtime/src/ps2_craft.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
