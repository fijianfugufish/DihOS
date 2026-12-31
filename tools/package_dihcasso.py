"""Create and verify an ARM Hyper-V update package without touching a VM disk."""
from pathlib import Path
import argparse
import datetime
import hashlib
import json
import shutil

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest().upper()


def verify(package):
    manifest = json.loads((package / 'manifest.json').read_text(encoding='utf-8-sig'))
    if manifest['version'] != 1 or not manifest['files']:
        raise ValueError('Invalid package manifest')
    paths = set()
    for entry in manifest['files']:
        name = entry['path']
        path = (package / name).resolve()
        if not path.is_relative_to(package.resolve()) or name.casefold() in paths:
            raise ValueError(f'Unsafe or duplicate manifest path: {name}')
        paths.add(name.casefold())
        if '/logs/' in name.casefold() or path.stat().st_size != entry['size'] or sha(path) != entry['sha256'].upper():
            raise ValueError(f'Package verification failed: {name}')
    actual = {p.relative_to(package).as_posix().casefold() for p in package.rglob('*') if p.is_file() and p != package / 'manifest.json'}
    if paths != actual:
        raise ValueError('Package has missing or unlisted files')
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', default='build/dihscover-init-fix-20261106')
    parser.add_argument('--output', default='build/dihcasso-hyperv-20261106')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    base, output = (ROOT / args.base).resolve(), (ROOT / args.output).resolve()
    if not output.is_relative_to((ROOT / 'build').resolve()):
        raise ValueError('Output must stay inside the workspace build directory')
    parent = verify(base)
    app = 'OS/System/Programs/Dihcasso/'
    overlay = {
        'EFI/BOOT/BOOTAA64.EFI': 'build/BOOTAA64.EFI',
        'OS/aa64/STAGE2.EFI': 'build/STAGE2.EFI',
        'OS/aa64/KERNEL.ELF': 'build/dihcasso-kernel-aa64.elf',
        app + 'dihcasso.sacx': 'build/sacx/dihcasso.sacx',
        'OS/System/Programs/Image Viewer/image_viewer.sacx': 'build/sacx/dihcasso.sacx',
        app + 'README.md': 'docs/dihcasso.md',
    }
    for name in ('Sans.ttf', 'Serif.ttf', 'Mono.ttf', 'notosans-OFL.txt', 'notoserif-OFL.txt', 'notosansmono-OFL.txt'):
        path = 'OS/System/Fonts/Web/' + name
        overlay[path] = path
    if args.check:
        proof = json.loads((output / (app + 'PACKAGE.json')).read_text())
        if proof['parent_build'] != parent['build'] or proof['parent_package'] != base.name:
            raise ValueError('Package parent does not match the selected base')
        expected = proof['overlay_sha256']
        if set(expected) != set(overlay):
            raise ValueError('Package overlay is incomplete')
    else:
        expected = {name: sha(ROOT / source) for name, source in overlay.items()}
    if not args.check:
        if output.exists():
            raise FileExistsError(f'Use a new output path; package already exists: {output}')
        output.mkdir(parents=True)
        for entry in parent['files']:
            dest = output / entry['path']
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(base / entry['path'], dest)
        for name, source in overlay.items():
            dest = output / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / source, dest)
        build = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ') + '-' + expected['OS/aa64/KERNEL.ELF'][:12]
        (output / 'OS/System/BUILD.TXT').write_text(f'DihOS ARM64 Hyper-V build {build}\nDihcasso viewer and editor\nSystem file hashes: 0:/manifest.json\n', encoding='ascii')
        proof = {'parent_package': base.name, 'parent_build': parent['build'], 'architecture': 'aa64',
                 'overlay_sha256': expected, 'guest_validated': False, 'vhd_updated': False}
        (output / (app + 'PACKAGE.json')).write_text(json.dumps(proof, indent=2) + '\n')
        entries = [{'path': p.relative_to(output).as_posix(), 'size': p.stat().st_size, 'sha256': sha(p)}
                   for p in sorted(output.rglob('*')) if p.is_file()]
        (output / 'manifest.json').write_text(json.dumps({'version': 1, 'build': build, 'files': entries}, indent=2) + '\n', encoding='utf-8-sig')
    manifest = verify(output)
    for name, digest in expected.items():
        if sha(output / name) != digest:
            raise ValueError(f'Overlay mismatch: {name}')
    changed = set(overlay) | {'OS/System/BUILD.TXT'}
    for entry in parent['files']:
        if entry['path'] not in changed and sha(output / entry['path']) != entry['sha256'].upper():
            raise ValueError(f'Unrelated base file changed: {entry["path"]}')
    print(f'PASS: {len(manifest["files"])} files verified; Dihscover and other base assets preserved')
    print(f'Package ready: {output}')
    print('ARM64 kernel, Dihcasso, legacy launcher alias, fonts and licenses included; VHD unchanged')


if __name__ == '__main__':
    main()
