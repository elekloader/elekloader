"""Stage the reviewed Core revision for both web pages. No firmware inputs."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from elekloader.devices.digitakt_mk1 import DEVICE, TAKTONE
from elekloader.devices.digitone_mk1 import DEVICE as DN


def check(m):
    expected = dict(schema=1, spans=TAKTONE.spans, allow=TAKTONE.allow,
                    guard=TAKTONE.guard, update_max=TAKTONE.update_max,
                    ram=[TAKTONE.ddr_top, 0x47C00000],
                    digitakt={v: DEVICE.releases[v].syx_sha256 for v in TAKTONE.spans},
                    digitone=dict(version='1.43', sha256=DN.releases['1.43'].syx_sha256))
    for key, value in expected.items():
        if m.get(key) != json.loads(json.dumps(value)):
            raise ValueError(f'Taktone {key} changed. Review the Python and TypeScript profiles before publishing.')


def check_typescript(m):
    # Compare the actual exported profile, without parsing TypeScript as text.
    js = """import { TAKTONE as t } from './js/src/devices.ts';
    console.log(JSON.stringify({spans: t.spans, allow: t.allow, guard: t.guard,
                                update_max: t.updateMax, ramStart: t.ddrTop}));"""
    profile = json.loads(subprocess.check_output(
        ['node', '--input-type=module', '-e', js], cwd=ROOT))
    for key, value in profile.items():
        if value != (m['ram'][0] if key == 'ramStart' else m[key]):
            raise ValueError(f'TypeScript Taktone profile disagrees on {key}')


def stage(web, site):
    pin = Path(web) / 'taktone.ref'
    if not pin.exists():
        return None  # Older shop checkout.
    revision = pin.read_text().strip()
    if not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('Expected a full Taktone commit')
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / 'src'
        remote = os.environ.get('TAKTONE_REPOSITORY', 'https://github.com/water-feature/taktone.git')
        subprocess.run(['git', 'init', '-q', str(src)], check=True)
        subprocess.run(['git', 'fetch', '-q', '--depth=1', remote, revision], cwd=src, check=True)
        subprocess.run(['git', 'checkout', '-q', '--detach', revision], cwd=src, check=True)
        out = Path(tmp) / 'site'
        cache = os.environ.get('TAKTONE_CACHE', ROOT / 'build/taktone-cache')
        subprocess.run([sys.executable, 'tools/build_website.py', '--out', out, '--cache', cache],
                       cwd=src, check=True)
        m = json.loads((out / 'compatibility.json').read_text())
        check(m)
        check_typescript(m)
        prefix = 'taktone/' + revision + '/'
        for name in ('worker.js', 'core.zip', 'source-manifest.json', 'compatibility.json',
                     'PX-RE-LICENSE', 'PX-RE-NOTICE', 'runtime/pyodide.js', 'runtime/pyodide.asm.js',
                     'runtime/pyodide.asm.wasm', 'runtime/pyodide-lock.json', 'runtime/python_stdlib.zip',
                     'runtime/LICENSE', 'runtime/LICENSE-PYTHON'):
            site[prefix + name] = (out / name).read_bytes()
        site[prefix + 'LICENSE'] = (src / 'taktone-core/LICENSE.md').read_bytes()
        return dict(revision=revision, digitone=m['digitone'], digitakt=m['digitakt'])


if __name__ == '__main__':
    print(stage(sys.argv[1], {}))
