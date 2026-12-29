"""Checks the light on the whole scene. No game data needed."""
from pathlib import Path
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'light_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'light_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/light_test.c'), str(root / 'runtime/src/ps2_light.c'),
                str(root / 'runtime/src/ps2_cloud.c'), str(root / 'runtime/src/ps2_sea.c'), '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
