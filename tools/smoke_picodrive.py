"""PicoDrive の libretro コアを使う結合テスト (実機の BIOS は使わない)。

使い方: python tools/smoke_picodrive.py path/to/picodrive_libretro.dll
"""
import ctypes as c
from pathlib import Path
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build' / 'picodrive-smoke'
OUT.mkdir(parents=True, exist_ok=True)
CORE = c.CDLL(str(Path(sys.argv[1]).resolve()))
CB = c.CFUNCTYPE

class Descriptor(c.Structure):
    _fields_ = [('flags', c.c_uint64), ('ptr', c.c_void_p),
                ('offset', c.c_size_t), ('start', c.c_size_t),
                ('select', c.c_size_t), ('disconnect', c.c_size_t),
                ('length', c.c_size_t), ('name', c.c_char_p)]

class MemoryMap(c.Structure):
    _fields_ = [('descriptors', c.POINTER(Descriptor)), ('count', c.c_uint)]

class Game(c.Structure):
    _fields_ = [('path', c.c_char_p), ('data', c.c_void_p),
                ('size', c.c_size_t), ('meta', c.c_char_p)]

maps = {}
pixels = b''
width = height = pitch = 0
pixel_format = 0
buttons = set()
directory = str(OUT).encode()

@CB(c.c_bool, c.c_uint, c.c_void_p)
def environment(command, data):
    global pixel_format
    command &= ~0x10000  # experimental flag
    if command in (9, 30, 31):  # system/assets/save directories, deliberately empty
        c.cast(data, c.POINTER(c.c_char_p))[0] = directory
        return True
    if command == 10:
        pixel_format = c.cast(data, c.POINTER(c.c_int))[0]
        return pixel_format in (0, 1, 2)
    if command == 36:
        memory = c.cast(data, c.POINTER(MemoryMap)).contents
        for i in range(memory.count):
            d = memory.descriptors[i]
            maps[d.start] = (d.ptr + d.offset if d.ptr else 0, d.length)
        return True
    if command == 3:  # can duplicate video frames
        c.cast(data, c.POINTER(c.c_bool))[0] = True
        return True
    if command == 17:  # variable update
        c.cast(data, c.POINTER(c.c_bool))[0] = False
        return True
    return command in (11, 16, 18, 35)  # input descriptions/options/controller info

@CB(None, c.c_void_p, c.c_uint, c.c_uint, c.c_size_t)
def video(data, w, h, stride):
    global pixels, width, height, pitch
    if data:
        width, height, pitch = w, h, stride
        pixels = c.string_at(data, h * stride)

@CB(None, c.c_int16, c.c_int16)
def audio(left, right):
    pass

@CB(c.c_size_t, c.c_void_p, c.c_size_t)
def audio_batch(data, frames):
    return frames

@CB(None)
def poll():
    pass

@CB(c.c_int16, c.c_uint, c.c_uint, c.c_uint, c.c_uint)
def input_state(port, device, index, button):
    return int(port == 0 and device == 1 and button in buttons)

for name, callback in [('environment', environment), ('video_refresh', video),
                       ('audio_sample', audio), ('audio_sample_batch', audio_batch),
                       ('input_poll', poll), ('input_state', input_state)]:
    fn = getattr(CORE, 'retro_set_' + name)
    fn.argtypes = [type(callback)]
    fn(callback)
CORE.retro_init()
CORE.retro_load_game.argtypes = [c.POINTER(Game)]
CORE.retro_load_game.restype = c.c_bool
ROM = ROOT / 'build' / 'hullshader.32x'
path = str(ROM).encode()
rom = ROM.read_bytes()
assert len(rom) == 0x40000
buffer = c.create_string_buffer(rom)
game = Game(path, c.cast(buffer, c.c_void_p), len(rom), None)
assert CORE.retro_load_game(c.byref(game)), 'ROM load failed'
nm = subprocess.check_output([
    'C:/32X_Toolchain/sh2/bin/sh-elf-nm.exe', str(ROOT / 'build/hullshader.elf')], text=True)
state = int(next(line.split()[0] for line in nm.splitlines()
                 if line.endswith(' _app_state')), 16)

def frame(count=1, pad=()):
    global buttons
    buttons = set(pad)
    for _ in range(count):
        CORE.retro_run()

def value(offset):
    address, length = maps[0x06000000]
    pos = state - 0x06000000 + offset
    assert address and 0 <= pos <= length - 4
    a, b = struct.unpack('<HH', c.string_at(address + pos, 4))
    return c.c_int32((a << 16) | b).value

# app_state (src/main.cpp) の並び
FRAMES, FPS, TESS_MODE, PARTITIONING, DISPLAY, FROZEN, PATCHES, DS_CALLS, TRIANGLES, DROPPED = range(0, 40, 4)
# libretro のボタン番号
MD_A, MD_B, MD_C, START, UP, DOWN, LEFT, RIGHT = 1, 0, 8, 3, 4, 5, 6, 7

def press(button):
    frame(12, (button,))
    frame(24)

def viewport():
    return pixels[20 * pitch:196 * pitch]

def save(name):
    """画面を PNG で保存する"""
    raw = bytearray()
    for row in range(height):
        raw.append(0)
        for col in range(width):
            if pixel_format == 1:
                v = struct.unpack_from('<I', pixels, row*pitch+col*4)[0]
                raw.extend(((v>>16)&255, (v>>8)&255, v&255))
            else:
                v = struct.unpack_from('<H', pixels, row*pitch+col*2)[0]
                shift, green = (11, 63) if pixel_format == 2 else (10, 31)
                raw.extend((((v>>shift)&31)*255//31, ((v>>5)&green)*255//green, (v&31)*255//31))
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    (OUT/f'{name}.png').write_bytes(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(bytes(raw))) + chunk(b'IEND', b''))

def cracks():
    """地形の中に見える空の画素の数。カメラは地形の上にあるので、各列で地形より下に空は現れないはず"""
    count = 0
    for x in range(320):
        ground = False
        for y in range(20 + 60, 196):  # この範囲の空は 1 色
            v = struct.unpack_from('<H', pixels, y * pitch + x * 2)[0]
            sky = (v >> 11, v >> 6 & 31, v & 31) == (23, 27, 29)
            count += ground and sky
            ground |= not sky
    return count

def check(label):
    """1 秒動かして速さと統計を表示する"""
    before = value(FRAMES)
    frame(60)
    fps = value(FRAMES) - before
    print(f'{label:28} {fps:3} fps  patch {value(PATCHES):3}  DS {value(DS_CALLS):5}  triangle {value(TRIANGLES):5}')
    assert value(DROPPED) == 0, 'Buffers are too small'
    assert fps >= 2, 'Too slow'
    return fps

try:
    while 0x06000000 not in maps or value(FRAMES) < 1:
        frame()
    # 島を 1 周以上飛ぶ
    rates = []
    for second in range(0, 48):
        rates.append(check(f'flight {second}'))
        if second % 6 == 0:
            save(f'flight-{second:02}')
    print('flight fps', min(rates), '-', max(rates))
    assert min(rates) >= 7, 'Too slow'

    # 視点を固定し、分割の設定だけを変えて比べる
    press(START)
    assert value(FROZEN) == 1
    save('frozen')
    lines = sum(pixels[y * pitch + x * 2:][:2][1] >> 3 == 31 and pixels[y * pitch + x * 2] & 31 > 24
                and pixels[y * pitch + x * 2 + 1] & 7 < 2 for y in range(20, 196) for x in range(320))
    assert lines > 60, 'LOD camera frustum is not drawn'
    still = viewport()
    frame(60)
    assert viewport() == still, 'Picture moved while frozen'
    patches = value(PATCHES)
    assert 0 < patches < 256, 'Frustum culling failed'
    adaptive = value(TRIANGLES)
    for part in ('odd', 'even', 'integer', 'pow2'):
        check(f'adaptive {part}')
        save(f'partition-{part}')
        press(MD_B)
    assert value(PARTITIONING) == 0
    press(MD_B)
    press(MD_B)  # integer
    expected = {1: 2, 2: 8, 4: 32}  # パッチ 1 枚の三角形の数
    for factor, triangles in expected.items():
        press(MD_A)
        check(f'uniform {factor} integer')
        save(f'uniform-{factor}')
        assert value(PATCHES) == patches
        assert value(TRIANGLES) == patches * triangles
        assert value(DS_CALLS) == patches * (factor + 1) ** 2
    press(MD_A)
    assert value(TESS_MODE) == 0
    press(MD_B)
    press(MD_B)
    assert value(TRIANGLES) == adaptive

    # 固定中もカメラは回せるが、HS の結果は変わらない
    still = viewport()
    frame(60, (LEFT,))
    frame(20)
    assert viewport() != still and value(TRIANGLES) == adaptive and value(PATCHES) == patches
    save('frozen-rotated')
    frame(120, (DOWN,))
    save('frozen-far')
    frame(240, (UP,))
    save('frozen-near')
    press(START)
    assert value(FROZEN) == 0

    for name in ('solid', 'wireframe', 'heatmap', 'solidwire'):
        press(MD_C)
        check(name)
        save(f'display-{name}')
    assert value(DISPLAY) == 0

    # 隣のパッチと分割数が違っても、すき間から空が見えない
    press(MD_C)
    for part in ('odd', 'even', 'integer', 'pow2'):
        for _ in range(12):
            frame(60)
            assert value(PATCHES) > 0 and cracks() == 0, f'Cracks in {part}'
        press(MD_B)
    print('no cracks')
    for _ in range(3):
        press(MD_C)
    assert value(DISPLAY) == 0

    # 分割数が最も多い設定で飛び続けても、バッファーがあふれない
    for _ in range(3):
        press(MD_A)
    for part in ('odd', 'even', 'integer', 'pow2'):
        for _ in range(6):
            check(f'uniform 4 {part}')
        press(MD_B)
    # 数 fps しか出ない設定でも、短い押下を見落とさない
    for i in range(8):
        frame(3, (MD_B,))
        frame(50)
        assert value(PARTITIONING) == (i + 1) % 4, 'Button press was lost'
    press(MD_A)
    assert value(TESS_MODE) == 0

    # 手動操作。端まで進んでも止まらずに描き続ける
    before = value(TRIANGLES)
    for buttons_held in ((UP,), (UP, LEFT), (DOWN,), (RIGHT,), (UP,)):
        frame(400, buttons_held)
        check(f'manual {buttons_held}')
        save('manual-' + '-'.join(map(str, buttons_held)))
    print(f'PASS: PicoDrive without console BIOS ({width}x{height})')
finally:
    CORE.retro_unload_game()
    CORE.retro_deinit()
