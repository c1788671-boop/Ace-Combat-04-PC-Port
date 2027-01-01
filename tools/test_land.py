"""Checks how the game's map is read for the land beyond its ground. No game data needed."""
from pathlib import Path
import re
import subprocess

from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
out = root / 'out' / 'land_test'
out.mkdir(parents=True, exist_ok=True)
compiler, env = compiler_environment()
exe = out / 'land_test.exe'
subprocess.run([compiler, '-std=gnu2x', '-O2', '-Wall', '-Wextra', '-I' + str(root / 'runtime/include'),
                str(root / 'tools/land_test.c'), str(root / 'runtime/src/ps2_land.c'),
                '-lm', '-o', str(exe)], check=True, env=env)
subprocess.run([str(exe)], check=True, env=env)

# the program and its shaders have to agree on how the ground is cut up
def number(file, name):
    return float(re.search(name + r'\s*=?\s*([0-9.]+)', (root / 'runtime' / file).read_text(encoding='utf-8')).group(1))

built = number('include/ps2_land.h', 'define PS2_LAND_BUILT')
wide = number('shaders/close.frag', 'WIDE')
near = number('include/ps2_light.h', 'define PS2_LIGHT_NEAR')
assert number('shaders/sea.glsl', r'l_built\[') * 4 == built * built, 'the shader has room for another number of tiles'
assert number('shaders/ground.glsl', 'SQUARE') == wide, 'the squares of what the ground is made of are not as wide as they are drawn'
assert number('shaders/ground.glsl', 'KINDS') == number('src/ps2_video.c', 'define CLOSE_KINDS'), 'there are not as many kinds of ground'
for times in (1.0, number('shaders/ground.glsl', 'WIDER'), number('shaders/ground.glsl', 'WIDEST')):
    for step in (1.0, 0.6, 0.8):    # as they lie, and turned (TURNED)
        assert abs(near * step / wide / times - round(near * step / wide / times)) < 1e-9, 'the ground would jump where the place begins anew'
# and on the trees
for ours, theirs in (('define TREES_HIGH', 'TALL'), ('define TREES_LAST', 'LAST'), ('define TREES_OWN', 'FLAT_TO')):
    assert number('src/ps2_video.c', ours) == number('shaders/ground.glsl', r'\b' + theirs), 'the trees are cut off: ' + theirs
for name in ('OWN', 'FLAT', 'FLAT_TO'):
    assert number('shaders/trees.vert', r'\b' + name + ' ') == number('shaders/ground.glsl', r'\b' + name + ' '), 'trees are drawn twice, or not at all: ' + name

# around the camera all tiles lie side by side, and a place is found there by its metres alone: none may lie where another belongs, and it has to reach
# beyond the trees that are drawn one by one all around
tiles = number('src/ps2_video.c', 'define WOODS_TILES')
assert number('include/ps2_land.h', 'define PS2_LAND_SIDE') / 2 % tiles == 0, 'the woods around the camera are not where they grow'
assert (tiles - 1) / 2 * 2048 / 4.92 - 20 > number('shaders/ground.glsl', r'\bOWN ') + 2 * number('shaders/ground.glsl', r'\bTALL '), 'the woods end before the trees do'
# and where the lines of sight are told that no tree is near, none may be: the picture that says so looks as far around each dot as the shader believes
dot = 2048 / 4.92 / 64
assert number('shaders/ground.glsl', 'SPARE') <= number('shaders/grow.frag', 'DOTS') * dot, 'trees would be left out'
reach = number('shaders/ground.glsl', r'\bREACH') * number('shaders/ground.glsl', r'\bAPART')
assert number('shaders/ground.glsl', 'SPARE') > 2 * reach, 'it takes too many looks to find out'
assert 64 * 2 * (number('shaders/ground.glsl', 'SPARE') - reach) > number('shaders/ground.glsl', r'\bFLAT_TO '), 'the looks do not reach to the last trees'
# a house stands on one dot of a tile: where its streets run and how high it is are looked up by tile and dot
dots = number('include/ps2_land.h', 'define PS2_LAND_DOTS')
houses = number('include/ps2_land.h', 'define PS2_LAND_HOUSES')
ground = (root / 'runtime/shaders/ground.glsl').read_text(encoding='utf-8')
assert tiles == built and f'A_TILE / {dots:.1f}' in ground and f'(tile & {int(tiles) - 1}) * {int(dots)}' in ground, 'the houses are not where their roofs are'
assert number('shaders/ground.glsl', r'\bHOUSED') == 1 + houses, 'there are houses in the wrong towns'
# every picture that a shader asks for in that set has a place in it
asked = {int(n) for f in (root / 'runtime/shaders').iterdir() if f.suffix in ('.glsl', '.frag', '.vert') for n in re.findall(r'set = 2, binding = (\d+)', f.read_text(encoding='utf-8'))}
assert max(asked) + 1 == number('src/ps2_video.c', r'VkDescriptorSetLayoutBinding all\[') == number('src/ps2_video.c', r'VkImageView sea_maps\[') + 1, 'a picture has no place in its set'
