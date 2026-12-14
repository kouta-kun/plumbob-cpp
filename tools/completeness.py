#!/usr/bin/env python3
"""Reports how much of native/ has a C++ counterpart. --list names the files that do not."""
import pathlib
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parents[2]
files = subprocess.run(["git", "-C", str(root), "ls-files", "native/*.cs"], check=True, capture_output=True,
                       text=True).stdout.split()
totals = {}
missing = []
for name in files:
    project = name.split("/")[1]
    stem = root / "cpp" / name.removeprefix("native/").removesuffix(".cs")
    lines = (root / name).read_bytes().count(b"\n")
    done = any(stem.with_name(stem.name + suffix).is_file() for suffix in (".cpp", ".hpp"))
    total = totals.setdefault(project, [0, 0, 0, 0])
    total[0] += done
    total[1] += 1
    total[2] += lines if done else 0
    total[3] += lines
    if not done:
        missing.append(name)

for project, (done, count, done_lines, lines) in sorted(totals.items()):
    print(f"{project:20} {done:4}/{count:<4} files  {done_lines:6}/{lines:<6} C# lines")
if "--list" in sys.argv[1:]:
    print("\n".join(missing))
