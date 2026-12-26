#!/usr/bin/env python3
"""make_iso.py <elf> <game> <workspace> <out.iso>: a self-booting disc with the client and the game's files.

The files go into a few large archives (P0.PAK, ...) listed in FILES.IDX, which ps2/vfs.cpp serves as "pak:/game"
and "pak:/work". Only the base game goes on it (see KEEP). Needs xorriso, PS2DEV and PS2SDK.
The disc also carries indexes of the game's files (tools/index), which spare the console reading them all at start-up.
The program that makes them is built with CMake into ps2/build/host; SIMS_INDEX names one already built.
The disc holds the game's own data: it is for its owner only.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

PAK_LIMIT = 1 << 30  # offsets are 32-bit and signed on the IOP
# The base game only. A disc above CD size is read as a DVD, which the console's driver does not read without a UDF
# file system, and xorriso writes none. So the expansions, the other neighbourhoods, the downloaded content and the sound
# are left out.
KEEP = {'gamedata', 'uigraphics', 'userdata', 'templateuserdata', 'expansionshared'}
# ExpansionShared.far holds the careers (see trim_shared). Its folder's sound bank is large, and SkinsBuy is clothes the expansions sell.
SKIP = {'sound', 'skinsbuy'}
# The game counts an expansion as installed if its GameData/Ranger*.iff is there, as it is in a collection's install.
SKIP_PREFIX = 'ranger'
SKIP_SUFFIX = ('.exe', '.dll')


def index_tool():
    if 'SIMS_INDEX' in os.environ:
        return os.environ['SIMS_INDEX']
    source = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    build = os.path.join(source, 'ps2', 'build', 'host')
    subprocess.run(['cmake', '-S', source, '-B', build, '-DPLUMBOB_WERROR=OFF'], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', build, '--target', 'sims_index', '--parallel'], check=True,
                   stdout=subprocess.DEVNULL)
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


def trim_shared(source, out):
    """A copy of ExpansionShared.far without the expansions' objects and socials: of its .iff files, only work.iff
    (the careers). The game reads this archive with or without an expansion installed, notices about them and all."""
    with open(source, 'rb') as far:
        data = far.read()
    at = struct.unpack_from('<I', data, 12)[0]
    count, at = struct.unpack_from('<I', data, at)[0], at + 4
    body, manifest, kept = bytearray(data[:16]), bytearray(), 0
    for _ in range(count):
        size, _, offset, length = struct.unpack_from('<IIII', data, at)
        name = data[at + 16:at + 16 + length]
        at += 16 + length
        if name.lower().endswith(b'.iff') and name.lower() != b'work.iff':
            continue
        manifest += struct.pack('<IIII', size, size, len(body), length) + name
        body += data[offset:offset + size]
        kept += 1
    struct.pack_into('<I', body, 12, len(body))
    with open(out, 'wb') as far:
        far.write(body + struct.pack('<I', kept) + manifest)


def main():
    elf, game, workspace, out = sys.argv[1:]
    out = os.path.abspath(out)
    irx = os.path.join(os.environ['PS2SDK'], 'iop', 'irx')
    tool = index_tool()
    with tempfile.TemporaryDirectory(dir=os.path.dirname(out)) as scratch:
        disc = os.path.join(scratch, 'disc')
        os.mkdir(disc)
        index, game_files, game_folders = [], [], []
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
                    below_root = os.path.relpath(source, root)
                    if prefix == 'game' and name.lower() == 'expansionshared.far':
                        trimmed = os.path.join(scratch, name)
                        trim_shared(source, trimmed)
                        source = trimmed
                    add(f'{where}/{name}', source)
                    if prefix == 'game':
                        game_files.append((below_root, source))
        for name, path in make_indexes(tool, scratch, game_files, game_folders):
            add(f'game/{name}', path)
        pak.close()
        with open(os.path.join(disc, 'FILES.IDX'), 'w', newline='\n') as listing:
            listing.write('\n'.join(index) + '\n')
        with open(os.path.join(disc, 'SYSTEM.CNF'), 'w', newline='') as config:
            config.write('BOOT2 = cdrom0:\\SIMS_000.01;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n')
        strip = os.path.join(os.environ['PS2DEV'], 'ee', 'bin', 'mips64r5900el-ps2-elf-strip')
        subprocess.run([strip, '-o', os.path.join(disc, 'SIMS_000.01'), elf], check=True)
        for name in ('usbd', 'ps2mouse'):
            shutil.copy(os.path.join(irx, name + '.irx'), os.path.join(disc, name.upper() + '.IRX'))
        subprocess.run(['xorriso', '-as', 'mkisofs', '-quiet', '-iso-level', '2', '--norock', '-sysid', 'PLAYSTATION',
                        '-V', 'SIMS', '-o', out, disc], check=True)
    print(f'{out}: {os.path.getsize(out) / 1e9:.2f} GB, {len(index)} entries')


if __name__ == '__main__':
    main()
