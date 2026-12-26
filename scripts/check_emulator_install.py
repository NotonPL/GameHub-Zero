#!/usr/bin/env python3
"""Verify that install_emulators.sh covers every default backend and core.

The script is executed with fake apt/dpkg tools.  No package is installed and
no network access is used.  Package fixtures use Debian's libretro naming;
the installer must normalize '-'/'_' so it does not miss names such as
libretro-genesis-plus-gx.
"""

from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
CONFIG = (ROOT / "src/core/gz_config.c").read_text(encoding="utf-8")


def mappings(variable: str):
    pattern = (
        rf'gz_json_obj_set\({variable},\s*"([^"]+)",\s*'
        r'gz_json_new_str\("([^"]+)"\)\)'
    )
    return dict(re.findall(pattern, CONFIG))


BACKENDS = mappings("defs")
CORES = mappings("cores")
BACKEND_PACKAGES = {
    "retroarch": "retroarch",
    "dosbox": "dosbox",
    "scummvm": "scummvm",
    "vice": "vice",
    "fuse": "fuse-emulator",
    "hatari": "hatari",
    "stella": "stella",
    "mupen64plus": "mupen64plus-ui-console",
    "fs-uae": "fs-uae",
}
CORE_PACKAGES = {
    "nestopia_libretro": "libretro-nestopia",
    "snes9x_libretro": "libretro-snes9x",
    "gambatte_libretro": "libretro-gambatte",
    "mgba_libretro": "libretro-mgba",
    "genesis_plus_gx_libretro": "libretro-genesis-plus-gx",
    "pcsx_rearmed_libretro": "libretro-pcsx-rearmed",
    "mupen64plus_next_libretro": "libretro-mupen64plus-next",
    "puae_libretro": "libretro-puae",
    "mednafen_pce_fast_libretro": "libretro-mednafen-pce-fast",
    "stella_libretro": "libretro-stella",
    "prosystem_libretro": "libretro-prosystem",
    "handy_libretro": "libretro-handy",
    "mednafen_wswan_libretro": "libretro-mednafen-wswan",
    "race_libretro": "libretro-race",
}

errors = []
for platform, backend in BACKENDS.items():
    if backend != "linux" and backend not in BACKEND_PACKAGES:
        errors.append(f"no apt mapping for default backend {backend} ({platform})")
expected_packages = {
    BACKEND_PACKAGES[backend]
    for backend in BACKENDS.values()
    if backend in BACKEND_PACKAGES
}
for platform, core in CORES.items():
    if core not in CORE_PACKAGES:
        errors.append(f"no apt fixture for default core {core} ({platform})")
    else:
        expected_packages.add(CORE_PACKAGES[core])

fetch_script = (ROOT / "scripts/fetch_cores.sh").read_text(encoding="utf-8")
fetch_match = re.search(r'^CORES="([^"]+)"', fetch_script, re.MULTILINE)
fetch_cores = set(fetch_match.group(1).split()) if fetch_match else set()
expected_fetch = {
    core[:-len("_libretro")] if core.endswith("_libretro") else core
    for core in CORES.values()
}
missing_fetch = sorted(expected_fetch - fetch_cores)
if missing_fetch:
    errors.append("fetch_cores.sh omits default cores: " + ", ".join(missing_fetch))

# Include optional cores which must not be pulled in merely because their names
# share a prefix with a default core.
available = sorted(set(CORE_PACKAGES.values()) | {
    "libretro-snes9x2010",
    "libretro-mupen64plus-next-develop",
    "libretro-mupen64plus-next-gles2",
    "libretro-stella2023",
    "libretro-puae2021",
})
optional = set(available) - set(CORE_PACKAGES.values())

with tempfile.TemporaryDirectory(prefix="gz-install-test-") as tmp:
    tmp_path = Path(tmp)
    fakebin = tmp_path / "bin"
    tools = tmp_path / "tools"
    fakebin.mkdir()
    tools.mkdir()
    home = tmp_path / "home"
    home.mkdir()
    log = tmp_path / "apt.log"

    for tool in ("awk", "grep", "tr", "mkdir"):
        source = shutil.which(tool)
        if not source:
            errors.append(f"test requires {tool}")
            continue
        (tools / tool).symlink_to(source)

    scripts = {
        "id": "#!/bin/sh\nprintf '0\\n'\n",
        "dpkg-query": "#!/bin/sh\nexit 1\n",
        "apt-get": (
            "#!/bin/sh\n"
            "printf 'apt-get %s\\n' \"$*\" >> \"$GZ_TEST_LOG\"\n"
            "exit 0\n"
        ),
        "apt-cache": (
            "#!/bin/sh\n"
            "if [ \"$1\" = search ]; then\n"
            "  printf '%s\\n' \"$GZ_TEST_AVAIL\" | tr ' ' '\\n'\n"
            "fi\n"
            "exit 0\n"
        ),
        "gamehub-zero": "#!/bin/sh\nexit 0\n",
    }
    for name, content in scripts.items():
        path = fakebin / name
        path.write_text(content, encoding="utf-8")
        path.chmod(0o755)

    env = os.environ.copy()
    env.update({
        "PATH": f"{fakebin}:{tools}",
        "HOME": str(home),
        "GZ_TEST_LOG": str(log),
        "GZ_TEST_AVAIL": " ".join(available),
    })
    result = subprocess.run(
        ["/bin/bash", str(ROOT / "scripts/install_emulators.sh")],
        cwd=ROOT,
        env=env,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        timeout=30,
        check=False,
    )
    log_text = log.read_text(encoding="utf-8") if log.exists() else ""
    installed = {
        line.split()[-1]
        for line in log_text.splitlines()
        if line.startswith("apt-get install -y ") and len(line.split()) == 4
    }
    missing = sorted(expected_packages - installed)
    unwanted = sorted(optional & installed)
    if result.returncode != 0:
        errors.append(f"installer exited with {result.returncode}")
    if missing:
        errors.append("packages not requested by installer: " + ", ".join(missing))
    if unwanted:
        errors.append("unwanted core variants installed: " + ", ".join(unwanted))
    if errors:
        print("Emulator installation coverage: FAIL", file=sys.stderr)
        for error in errors:
            print(f"  - {error}", file=sys.stderr)
        print("--- installer output ---", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        print("--- apt commands ---", file=sys.stderr)
        print(log_text, file=sys.stderr)
        sys.exit(1)

print(f"Emulator installation coverage: OK ({len(expected_packages)} packages)")
