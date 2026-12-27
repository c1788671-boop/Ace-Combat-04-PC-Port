"""Checks how aircraft are torn apart when they are shot down. No game data needed."""
from pathlib import Path
import re
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'wreck_test'
out.mkdir(parents=True, exist_ok=True)
source = (root / 'runtime/src/ps2_wreck.c').read_text(encoding='utf-8')
header = (root / 'runtime/include/ps2_wreck.h').read_text(encoding='utf-8')
shader = (root / 'runtime/shaders/wreck.glsl').read_text(encoding='utf-8')
block = (root / 'runtime/shaders/sea.glsl').read_text(encoding='utf-8')


def numbers(text, begin, end):
    """The numbers of a function, without the f of C and the u of unsigned ones."""
    body = text[text.index(begin):]
    body = body[:body.index(end)]
    return [float(n) for n in re.findall(r'(?<![\w.])(\d+(?:\.\d+)?)(?:[fu]\b|(?![\w.]))', body)]


# the edge of a tear is worked out twice: here for what is fixed to it, in the shader for the skin
assert numbers(source, 'static float steps(', '#define TEAR') == numbers(shader, 'float wreck_steps(', '// Smooth noise'), \
    'ps2_wreck.c and wreck.glsl tear in different ways'
assert '1597334673u' in source and '3812015801u' in source and '1597334673u' in shader and '3812015801u' in shader
most, pieces, cuts, holes, marks = (int(re.search(r'#define PS2_WRECK_%s (\d+)' % n, header).group(1)) for n in ('MOST', 'PIECES', 'CUTS', 'HOLES', 'MARKS'))
for name, size in (('w_piece', 3 * most * pieces), ('w_state', most * pieces), ('w_cut', 3 * most * cuts), ('w_hole', most * holes), ('w_mark', marks)):
    assert int(re.search(r'\b%s\[(\d+)\]' % name, block).group(1)) == size, name + ' has another size in sea.glsl'

compiler, env = compiler_environment()
exe = out / 'wreck_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/wreck_test.c'), str(root / 'runtime/src/ps2_wreck.c'), str(root / 'runtime/src/ps2_model.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)
