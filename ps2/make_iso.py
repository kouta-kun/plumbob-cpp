#!/usr/bin/env python3
"""make_iso.py <elf> <game> [workspace] <out.iso>: a self-booting disc with the client and the game's files.
In a folder made by ps2/package.sh, which has the program beside this script: make_iso.py [game [out.iso]].

The files go into a few large archives (P0.PAK, ...) listed in FILES.IDX, which ps2/vfs.cpp serves as "pak:/game"
and "pak:/work". Only the base game goes on it (see KEEP). Needs xorriso and Pillow; outside a package also PS2DEV and
PS2SDK. Without a workspace the player profile is imported from the game into a temporary one.
The disc also carries indexes of the game's files (tools/index), which spare the console reading them all at start-up,
and the catalog's pictures, made ahead by the same program. The Sims' textures go on it at half size, laid out as the
PS2 draws them (Base/GsImage.hpp).
The program that makes them is built with CMake into ps2/build/host; SIMS_INDEX names one already built.
The disc holds the game's own data: it is for its owner only.
"""
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
PACKAGED = os.path.exists(os.path.join(HERE, 'sims_ps2.elf'))  # ps2/package.sh's folder
PAK_LIMIT = 1 << 30  # offsets are 32-bit and signed on the IOP
# The base game only. A disc above CD size is read as a DVD, which the console's driver does not read without a UDF
# file system, and xorriso writes none. So the expansions, the other neighbourhoods, the downloaded content and the sound
# are left out.
KEEP = {'gamedata', 'uigraphics', 'userdata', 'templateuserdata', 'expansionshared'}
# ExpansionShared.far holds the careers (see trim_shared). Its folder's sound bank is large, and SkinsBuy is clothes the expansions sell.
SKIP = {'sound', 'skinsbuy', 'logos'}  # UIGraphics/Logos: the installer's pictures
# The game counts an expansion as installed if its GameData/Ranger*.iff is there, as it is in a collection's install.
SKIP_PREFIX = 'ranger'
SKIP_SUFFIX = ('.exe', '.dll')


def index_tool():
    if 'SIMS_INDEX' in os.environ:
        return os.environ['SIMS_INDEX']
    if PACKAGED:
        return os.path.join(HERE, 'sims_index')
    source = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    build = os.path.join(source, 'ps2', 'build', 'host')
    configure = ['cmake', '-S', source, '-B', build, '-DPLUMBOB_WERROR=OFF']
    env = dict(os.environ)
    if shutil.which('ccache'):  # another worktree's build of the same sources is then reused
        configure.append('-DCMAKE_CXX_COMPILER_LAUNCHER=ccache')
        env.setdefault('CCACHE_BASEDIR', os.path.dirname(source))
    subprocess.run(configure, check=True, stdout=subprocess.DEVNULL, env=env)
    subprocess.run(['cmake', '--build', build, '--target', 'sims_index', '--parallel', '4'], check=True,
                   stdout=subprocess.DEVNULL, env=env)
    return os.path.join(build, 'sims_index')


def make_indexes(tool, scratch, game_files, game_folders):
    """The indexes of exactly the game files the disc gets: (name below the game folder, path) pairs."""
    stage, made = os.path.join(scratch, 'stage'), os.path.join(scratch, 'made')
    for folder in game_folders:
        os.makedirs(os.path.join(stage, folder), exist_ok=True)
    for name, source in game_files:
        os.makedirs(os.path.dirname(os.path.join(stage, name)), exist_ok=True)
        os.symlink(os.path.abspath(source), os.path.join(stage, name))
    subprocess.run([tool, stage, made], check=True)
    return sorted((os.path.relpath(os.path.join(directory, name), made), os.path.join(directory, name))
                  for directory, _, files in os.walk(made) for name in files)


def english_strings(body):
    """A language-coded string table (format -3) with only the English strings, as the engine picks them
    (StringTable::Pick: entries of language 0 count, and numbering restarts where the language changes)."""
    if len(body) < 4 or struct.unpack_from('<h', body)[0] != -3:
        return body
    picked, previous, number, at = [], None, 0, 4
    for _ in range(struct.unpack_from('<h', body, 2)[0]):
        language = body[at]
        value_end = body.index(0, at + 1)
        end = body.index(0, value_end + 1) + 1
        effective = language or 1
        if effective != previous:
            number, previous = 0, effective
        if effective == 1:
            entry = b'\x01' + body[at + 1:end]
            if number < len(picked):
                picked[number] = entry
            else:
                picked.append(entry)
            number += 1
        at = end
    return struct.pack('<hh', -3, len(picked)) + b''.join(picked)


def english_iff(data):
    """An IFF file without the other languages' strings, and without the resource map (the offsets in it would be
    wrong; the engine reads the chunks in order)."""
    if not data.startswith(b'IFF FILE '):
        return data
    out, at = bytearray(data[:60]) + bytes(4), 64
    try:
        while at + 76 <= len(data):
            kind, size = data[at:at + 4], struct.unpack_from('>I', data, at + 4)[0]
            if size < 76 or at + size > len(data):
                return data
            body = data[at + 76:at + size]
            if kind in (b'STR#', b'CTSS', b'TTAs'):
                body = english_strings(body)
            if kind != b'rsmp':
                out += kind + struct.pack('>I', 76 + len(body)) + data[at + 8:at + 76] + body
            at += size
    except (IndexError, ValueError, struct.error):
        return data  # a table that does not parse stays as it is, for the engine to report
    return bytes(out) if at == len(data) else data


# The Sims' textures: everything painted on them is in these two folders, as 8-bit BMPs.
SIM_TEXTURES = ('gamedata/skins/', 'gamedata/textures/', 'expansionshared/')
# Small pictures the lot repeats over its roofs.
ROOF_TEXTURES = 'gamedata/roofs/'


def half_bmp(data):
    """An 8-bit uncompressed BMP at half the size, with its own palette; anything else as it is. A console has little
    memory for the Sims' textures and draws them small."""
    if len(data) < 54 or data[:2] != b'BM' or struct.unpack_from('<H', data, 28)[0] != 8 or struct.unpack_from('<I', data, 30)[0]:
        return data
    width, height = struct.unpack_from('<ii', data, 18)
    if width < 16 or abs(height) < 16:
        return data
    picture = Image.open(io.BytesIO(data))
    if picture.mode not in ('P', 'L'):
        return data
    colours = picture if picture.mode == 'P' else picture.convert('P')
    small = picture.convert('RGB').resize((width // 2, abs(height) // 2), Image.Resampling.BOX)
    out = io.BytesIO()
    small.quantize(palette=colours, dither=Image.Dither.NONE).save(out, 'BMP')
    return out.getvalue()


class Pictures:
    """Pictures made into what the PS2 draws (Base/GsImage.hpp), by sims_index --gsi."""

    def __init__(self, tool):
        self.process = subprocess.Popen([tool, '--gsi'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.made = 0

    def convert(self, data, use, otherwise=None):
        """The picture for data, a game's BMP or TGA used as `use` says (tools/index/gsi.hpp), or else `otherwise`, by
        default data itself."""
        self.process.stdin.write(struct.pack('<Ic', len(data), use.encode()) + data)
        self.process.stdin.flush()
        size = struct.unpack('<I', self.process.stdout.read(4))[0]
        if not size:
            return data if otherwise is None else otherwise
        self.made += 1
        return self.process.stdout.read(size)

    def close(self):
        self.process.stdin.close()
        if self.process.wait():
            raise RuntimeError('sims_index --gsi failed')


def sim_texture(data, pictures):
    """A Sim texture at half size, as the PS2 draws it."""
    return pictures.convert(half_bmp(data), 't')


# The interface's pictures that a screen reads through loaders of their own (SimsSDL/UI) and so are converted their own
# way or, under the name with a suffix, converted a second time. tools/index/gsi.cpp says what each use makes.
NEIGHBORHOOD_FRAMES = re.compile(rb'(nbhd/diffn1-n\d_8|downtown/dscreen0\d|visland/visland_(waves00\d|port|trees)|'
                                 rb'community/nscreen_unleashed_waves00\d|studiotown/dscreen_top_layer|'
                                 rb'magicland/dscreen_waves\d)\.bmp$')
BACKGROUNDS = re.compile(rb'(nbhd/(nscreen|dsgnfambkg|createacharback|pickbkg|pickbkgmagic)|downtown/dscreen|'
                         rb'visland/visland|community/nscreen_unleashed|studiotown/dscreen|magicland/dscreen)\.bmp$')
EXTRA_USES = ((re.compile(rb'/largeback\.bmp$'), b'~l', 'l'),
              (re.compile(rb'^cpanel/catalog/thumbtemplate\.bmp$'), b'~f', 'f'),
              (re.compile(rb'^cpanel/catalogunknown\.bmp$'), b'~g', 'g'),
              (re.compile(rb'^cpanel/people/peopletemplate\.bmp$'), b'~o', 'o'))
TILER, TILER_ALPHA = b'nbhd/hotspotpopuptiler.tga', b'nbhd/hotspotpopupbkgalpha.bmp'


def interface_pictures(name, entry, others, pictures):
    """The (name, data) entries that take a UIGraphics picture's place."""
    key = name.lower().replace(b'\\', b'/')
    if key.endswith(b'.tga'):
        if key == TILER and TILER_ALPHA in others:
            alpha = others[TILER_ALPHA]
            return [(name, pictures.convert(struct.pack('<I', len(alpha)) + alpha + entry, 'r', entry))]
        return [(name, pictures.convert(entry, 'a'))]
    if not key.endswith(b'.bmp'):
        return [(name, entry)]
    if NEIGHBORHOOD_FRAMES.search(key):
        use = 'n'
    elif key.startswith(b'magicland/nhood_balloon'):
        use = 'p'
    elif key == b'cpanel/buttons/iconframe.bmp':
        use = 'i'
    else:
        use = 'u'
    made = [(name, pictures.convert(entry, use))]
    if BACKGROUNDS.search(key):
        for strip in range(8):
            made.append((name + b'~%d' % strip, pictures.convert(entry, str(strip))))
    for pattern, suffix, extra in EXTRA_USES:
        if pattern.search(key):
            made.append((name + suffix, pictures.convert(entry, extra)))
    return made


def far_entries(data):
    at = struct.unpack_from('<I', data, 12)[0]
    count, at = struct.unpack_from('<I', data, at)[0], at + 4
    for _ in range(count):
        size, _, offset, length = struct.unpack_from('<IIII', data, at)
        yield data[at + 16:at + 16 + length], data[offset:offset + size]
        at += 16 + length


def rewrite_far(data, keep, textures=None, interface=None):
    """A FAR archive of the entries keep() names, their IFF files English only; with textures (Pictures), its BMPs halved
    and converted, and with interface (Pictures), every picture converted. The entries keep the game's names."""
    body, manifest, kept = bytearray(data[:16]), bytearray(), 0
    others = {n.lower().replace(b'\\', b'/'): e for n, e in far_entries(data)} if interface else {}
    for name, entry in far_entries(data):
        if not keep(name.lower()):
            continue
        if name.lower().endswith(b'.iff'):
            entry = english_iff(entry)
        elif textures and name.lower().endswith(b'.bmp'):
            entry = sim_texture(entry, textures)
        for made_name, made in interface_pictures(name, entry, others, interface) if interface else [(name, entry)]:
            # DMA reads whole quadwords, so each entry starts on one.
            body += bytes(-len(body) % 16)
            manifest += struct.pack('<IIII', len(made), len(made), len(body), len(made_name)) + made_name
            body += made
            kept += 1
    struct.pack_into('<I', body, 12, len(body))
    return bytes(body) + struct.pack('<I', kept) + bytes(manifest)


def shared_keeps(name):
    """Of ExpansionShared.far's .iff files only work.iff (the careers): the game reads this archive with or without an
    expansion installed, so the expansions' objects, socials and notices would come with it."""
    return not name.endswith(b'.iff') or name == b'work.iff'


def for_disc(name, source, scratch, pictures):
    """The file to put on the disc for a game file: the game's own, or in scratch an English-only copy of it, or a
    Sim texture at half size as the PS2 draws it."""
    lower = name.lower()
    textures = lower.startswith(SIM_TEXTURES)
    roof = lower.startswith(ROOF_TEXTURES) and lower.endswith('.bmp')
    if not (roof or textures and lower.endswith('.bmp') or
            lower.startswith(('gamedata/', 'expansionshared/')) and lower.endswith(('.iff', '.far')) or
            lower == 'uigraphics/uigraphics.far'):
        return source
    with open(source, 'rb') as original:
        data = original.read()
    if lower.endswith('.iff'):
        made = english_iff(data)
    elif roof:
        made = pictures.convert(data, 't')
    elif lower.endswith('.bmp'):
        made = sim_texture(data, pictures)
    elif data.startswith(b'FAR!byAZ'):
        made = rewrite_far(data, shared_keeps if lower.endswith('expansionshared.far') else lambda _: True,
                           pictures if textures else None, pictures if lower.startswith('uigraphics/') else None)
    else:
        return source
    if made == data:
        return source
    copy = os.path.join(scratch, 'english', name)
    os.makedirs(os.path.dirname(copy), exist_ok=True)
    with open(copy, 'wb') as out:
        out.write(made)
    return copy


# The archives keep the files in this order, what a lot's load reads first and together: the drive seeks less.
DISC_ORDER = ('.idx', 'gamedata/uitext.iff', 'uigraphics/', 'gamedata/global/', 'gamedata/objects/', 'gamedata/animation/',
              'artpictures.bin', 'gamedata/', 'work/', 'userdata/')


def disc_rank(where):
    name = where.lower().removeprefix('game/')
    for rank, part in enumerate(DISC_ORDER):
        if name.startswith(part) or (part == '.idx' and name.endswith(part)):
            return rank
    return len(DISC_ORDER)


def arguments():
    """(program, game, workspace or None, image), asking for what a packaged run was not given."""
    given = sys.argv[1:]
    if PACKAGED:
        if len(given) > 2:
            sys.exit('usage: make_iso.py [game folder [out.iso]]')
        game = given[0] if given else input('Folder where The Sims is installed: ').strip().strip('\'"')
        out = given[1] if len(given) > 1 else 'sims_ps2.iso'
        return os.path.join(HERE, 'sims_ps2.elf'), os.path.expanduser(game), None, out
    if len(given) == 3:
        return given[0], given[1], None, given[2]
    if len(given) == 4:
        return tuple(given)
    sys.exit('usage: make_iso.py <elf> <game> [workspace] <out.iso>')


def check_game(game):
    there = {name.lower() for name in os.listdir(game)} if os.path.isdir(game) else set()
    missing = [name for name in ('GameData', 'UIGraphics', 'UserData') if name.lower() not in there]
    if missing:
        sys.exit(f"{game or '(nothing)'} is not an installation of The Sims: no {', '.join(missing)} folder in it")
    if not shutil.which('xorriso'):
        sys.exit('xorriso is needed and was not found')


def main():
    elf, game, workspace, out = arguments()
    check_game(game)
    out = os.path.abspath(out)
    irx = os.path.join(HERE, 'irx') if PACKAGED else os.path.join(os.environ['PS2SDK'], 'iop', 'irx')
    tool = index_tool()
    pictures = Pictures(tool)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(out)) as scratch:
        disc = os.path.join(scratch, 'disc')
        os.mkdir(disc)
        if workspace is None:
            workspace = os.path.join(scratch, 'workspace')
            profile = os.path.join(workspace, 'runtime', 'profiles', 'player')
            subprocess.run([tool, '--profile', os.path.abspath(game), profile], check=True)
        index, game_files, game_folders, wanted = [], [], [], []
        pak, offset, number = None, 0, -1

        def add(where, source):
            nonlocal pak, offset, number
            size = os.path.getsize(source)
            if pak is None or offset + size > PAK_LIMIT:
                if pak:
                    pak.close()
                number, offset = number + 1, 0
                pak = open(os.path.join(disc, f'P{number}.PAK'), 'wb')
            index.append(f'{number} {offset} {size} {where}')
            with open(source, 'rb') as data:
                shutil.copyfileobj(data, pak, 1 << 20)
            padding = -size % 2048
            pak.write(bytes(padding))
            offset += size + padding

        for root, prefix in ((game, 'game'), (os.path.join(workspace, 'runtime', 'profiles'), 'work/runtime/profiles')):
            for directory, dirs, files in os.walk(root):
                dirs[:] = sorted(d for d in dirs if (d.lower() in KEEP if directory == game else d.lower() not in SKIP))
                if directory == game:
                    files = []
                below = os.path.relpath(directory, root)
                where = prefix if below == '.' else prefix + '/' + below
                if not dirs and not files:
                    index.append(f'-1 0 0 {where}')
                    if prefix == 'game':
                        game_folders.append(below)
                for name in sorted(files):
                    if name.lower().endswith(SKIP_SUFFIX) or name.lower().startswith(SKIP_PREFIX):
                        continue
                    source = os.path.join(directory, name)
                    if prefix == 'game':
                        below_root = os.path.relpath(source, root)
                        original, source = source, for_disc(below_root, source, scratch, pictures)
                        # The catalog's roof pictures are made from the bitmaps themselves.
                        game_files.append((below_root, original if below_root.lower().startswith(ROOF_TEXTURES) else source))
                    wanted.append((f'{where}/{name}', source))
        pictures.close()
        print(f'{pictures.made} pictures converted')
        for name, path in make_indexes(tool, scratch, game_files, game_folders):
            wanted.append((f'game/{name}', path))
        for where, source in sorted(wanted, key=lambda file: disc_rank(file[0])):
            add(where, source)
        pak.close()
        with open(os.path.join(disc, 'FILES.IDX'), 'w', newline='\n') as listing:
            listing.write('\n'.join(index) + '\n')
        with open(os.path.join(disc, 'SYSTEM.CNF'), 'w', newline='') as config:
            config.write('BOOT2 = cdrom0:\\SIMS_000.01;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n')
        if PACKAGED:  # stripped already
            shutil.copy(elf, os.path.join(disc, 'SIMS_000.01'))
        else:
            strip = os.path.join(os.environ['PS2DEV'], 'ee', 'bin', 'mips64r5900el-ps2-elf-strip')
            subprocess.run([strip, '-o', os.path.join(disc, 'SIMS_000.01'), elf], check=True)
        if os.path.exists(elf + '.ovl'):
            shutil.copy(elf + '.ovl', os.path.join(disc, 'OVL.BIN'))
        for name in ('usbd', 'ps2mouse', 'ps2kbd'):
            shutil.copy(os.path.join(irx, name + '.irx'), os.path.join(disc, name.upper() + '.IRX'))
        subprocess.run(['xorriso', '-as', 'mkisofs', '-quiet', '-iso-level', '2', '--norock', '-sysid', 'PLAYSTATION',
                        '-V', 'SIMS', '-o', out, disc], check=True)
    print(f'{out}: {os.path.getsize(out) / 1e9:.2f} GB, {len(index)} entries')


if __name__ == '__main__':
    main()
