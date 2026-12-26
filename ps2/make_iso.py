#!/usr/bin/env python3
"""make_iso.py <elf> <game> <workspace> <out.iso>: a self-booting disc with the client and the game's files.

The files go into a few large archives (P0.PAK, ...) listed in FILES.IDX, which ps2/vfs.cpp serves as "pak:/game"
and "pak:/work". Only the base game goes on it (see KEEP). Needs xorriso, PS2DEV and PS2SDK.
The disc holds the game's own data: it is for its owner only.
"""
import os
import shutil
import subprocess
import sys
import tempfile

PAK_LIMIT = 1 << 30  # offsets are 32-bit and signed on the IOP
# The base game only. A disc above CD size is read as a DVD, which the console's driver does not read without a UDF
# file system, and xorriso writes none. So the expansions, the other neighbourhoods and the sound are left out.
KEEP = {'gamedata', 'uigraphics', 'userdata', 'downloads', 'templateuserdata', 'expansionshared'}
# ExpansionShared.far holds the careers. Its sound bank is most of its size.
SKIP = {'sound'}
SKIP_SUFFIX = ('.exe', '.dll')


def main():
    elf, game, workspace, out = sys.argv[1:]
    out = os.path.abspath(out)
    irx = os.path.join(os.environ['PS2SDK'], 'iop', 'irx')
    with tempfile.TemporaryDirectory(dir=os.path.dirname(out)) as disc:
        index = []
        pak, offset, number = None, 0, -1
        for root, prefix in ((game, 'game'), (os.path.join(workspace, 'runtime', 'profiles'), 'work/runtime/profiles')):
            for directory, dirs, files in os.walk(root):
                dirs[:] = sorted(d for d in dirs if (d.lower() in KEEP if directory == game else d.lower() not in SKIP))
                if directory == game:
                    files = []
                below = os.path.relpath(directory, root)
                where = prefix if below == '.' else prefix + '/' + below
                if not dirs and not files:
                    index.append(f'-1 0 0 {where}')
                for name in sorted(files):
                    if name.lower().endswith(SKIP_SUFFIX):
                        continue
                    source = os.path.join(directory, name)
                    size = os.path.getsize(source)
                    if pak is None or offset + size > PAK_LIMIT:
                        if pak:
                            pak.close()
                        number, offset = number + 1, 0
                        pak = open(os.path.join(disc, f'P{number}.PAK'), 'wb')
                    index.append(f'{number} {offset} {size} {where}/{name}')
                    with open(source, 'rb') as data:
                        shutil.copyfileobj(data, pak, 1 << 20)
                    padding = -size % 2048
                    pak.write(bytes(padding))
                    offset += size + padding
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
