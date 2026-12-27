#!/usr/bin/env python3
"""overlay_gen.py OUT LINKFILE OBJECT...: what linking the overlay needs, from the compiled objects.

Objects under an ovl/ directory are the overlay's. Written to OUT:
  linkfile  LINKFILE with the overlay's code in a section .ovl of its own. Templates and inline functions stay out of
            it: other code shares them, and objects made from them may outlive the overlay.
  ovl.s     a stub for each overlay function that other objects refer to: loads the overlay, then goes on into it.
  ovl.rsp   the linker options that route those references to the stubs.
"""
import os
import subprocess
import sys

out, linkfile, objects = sys.argv[1], sys.argv[2], sys.argv[3:]
nm = os.path.join(os.environ['PS2DEV'], 'ee', 'bin', 'mips64r5900el-ps2-elf-nm')


def symbols(path, which):
    listing = subprocess.run([nm, which, path], capture_output=True, text=True, check=True).stdout
    return [line.split()[-2:] for line in listing.splitlines() if len(line.split()) >= 2]


inside = [o for o in objects if '/ovl/' in o]
functions, shared = set(), set()
for path in inside:
    for kind, name in symbols(path, '--defined-only'):
        if kind == 'T':
            functions.add(name)
        elif kind == 'W':
            shared.add(name)
# A virtual call goes through the class's table, which gets no stub: a method in the overlay is only safe for a class
# whose objects are used while their screen is up, when the overlay is loaded. Those are named here.
SCREENS = ('OriginalFamilyPickerOverlay', 'OriginalNeighborhoodOverlay', 'OriginalOutfitPickerOverlay')
readelf = nm[:-len('nm')] + 'objdump'
for path in inside:
    defined = {name for kind, name in symbols(path, '--defined-only') if kind == 'T'}
    table = None
    for line in subprocess.run([readelf, '-r', path], capture_output=True, text=True, check=True).stdout.splitlines():
        if line.startswith('RELOCATION RECORDS FOR ['):
            table = line if '_ZTV' in line else None
            continue
        parts = line.split()
        if table and len(parts) == 3 and parts[2] in defined and not any(s in table for s in SCREENS):
            sys.exit(f'overlay: {path} has a class whose virtual methods would be in the overlay ({table.split("[")[1][:-2]}); '
                     'keep its file out of the overlay (build.sh)')
wanted = set()
for path in objects:
    if '/ovl/' not in path:
        wanted.update(name for _, name in symbols(path, '--undefined-only') if name in functions)

with open(os.path.join(out, 'ovl.rsp'), 'w') as rsp:
    rsp.writelines(f'-Wl,--wrap={name}\n' for name in sorted(wanted))

with open(os.path.join(out, 'ovl.s'), 'w') as stubs:
    stubs.write('\t.text\n')
    for name in sorted(wanted):
        stubs.write(f'''\t.globl __wrap_{name}
\t.ent __wrap_{name}
__wrap_{name}:
\tla $25, __real_{name}
\tlbu $24, ps2OverlayLoaded
\tbeqz $24, ovl_enter
\tjr $25
\t.end __wrap_{name}
''')
    # n32: arguments are in $4-$11 and $f12-$f19; $25 holds where to go on.
    saved = [f'${r}' for r in range(4, 12)] + ['$25', '$31']
    floats = [f'$f{r}' for r in range(12, 20)]
    store = ''.join(f'\tsd {r}, {8 * i}($sp)\n' for i, r in enumerate(saved))
    store += ''.join(f'\tswc1 {r}, {80 + 4 * i}($sp)\n' for i, r in enumerate(floats))
    load = store.replace('\tsd ', '\tld ').replace('\tswc1 ', '\tlwc1 ')
    stubs.write(f'\t.ent ovl_enter\novl_enter:\n\taddiu $sp, $sp, -128\n{store}\tmove $4, $25\n'
                f'\tjal ps2OverlayEnsure\n{load}\taddiu $sp, $sp, 128\n\tjr $25\n\t.end ovl_enter\n')

script = open(linkfile).read()
both = '\t\t*(.text)\n\t\t*(.text.*)\n'
assert both in script
kept = ''.join(f'\t\t*/ovl/*(.text.{name})\n' for name in sorted(shared))
script = script.replace(both, kept + '\t\t*(EXCLUDE_FILE(*/ovl/*) .text EXCLUDE_FILE(*/ovl/*) .text.*)\n')
end = '\tPROVIDE(_etext = .);'
assert end in script
script = script.replace(end, '\t.ovl ALIGN(64): {\n\t\t_ovl_start = .;\n\t\t*/ovl/*(.text .text.*)\n'
                        '\t\t. = ALIGN(64);\n\t\t_ovl_end = .;\n\t} :text\n\n' + end)
open(os.path.join(out, 'linkfile'), 'w').write(script)
print(f'overlay: {len(inside)} files, {len(wanted)} entry points')
