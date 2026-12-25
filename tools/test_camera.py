"""Checks how the cameras go with the aircraft, and what shakes them. No game data needed."""
from pathlib import Path
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'camera_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'camera_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/camera_test.c'), str(root / 'runtime/src/ps2_camera.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
