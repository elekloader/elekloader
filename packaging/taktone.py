"""Stage the reviewed Core revision for both web pages. No firmware inputs."""
import json
import hashlib
import io
from pathlib import Path
import re
import subprocess
import sys
import zipfile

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
    """Copy only checked data. Never fetch or execute converter sources here."""
    folder = Path(web) / 'taktone'
    lock = json.loads((folder / 'snapshot.json').read_text())
    revision = lock['revision']
    if not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('Expected a full Taktone commit')
    archive = (folder / 'core.zip').read_bytes()
    if hashlib.sha256(archive).hexdigest() != lock['sha256']:
        raise ValueError('Taktone archive does not match snapshot.json')
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        names = z.namelist()
        for name in names:
            if not re.fullmatch(r'core/internal/[a-zA-Z0-9_./-]+', name) or '..' in name.split('/'):
                raise ValueError('Invalid path in Taktone archive')
            if not name.endswith(('.py', '.json', '/LICENSE', '/NOTICE')):
                raise ValueError('Unexpected Taktone file type')
        for required in ('browser_bridge.py', 'convert.py', 'source/LICENSE',
                         'tooling/elekloader-upstream/LICENSE', 'tooling/elekloader-upstream/NOTICE'):
            if names.count('core/internal/' + required) != 1:
                raise ValueError('Missing or duplicate Taktone file: ' + required)
    m = lock['compatibility']
    check(m)
    check_typescript(m)
    site['taktone/core.zip'] = archive
    site['taktone/snapshot.json'] = (folder / 'snapshot.json').read_bytes()
    return dict(revision=revision, sha256=lock['sha256'], digitone=m['digitone'],
                digitakt=m['digitakt'], updateMax=m['update_max'])


def optional_stage(web, site):
    if not (Path(web) / 'taktone').exists():
        return None
    try:
        return stage(web, site)
    except (ValueError, TypeError, KeyError, AttributeError, OSError, zipfile.BadZipFile,
            subprocess.CalledProcessError) as exc:
        print(f'WARNING: using standalone Taktone conversion: {exc}', file=sys.stderr)
        return None


if __name__ == '__main__':
    # CI checks proposed snapshots strictly. Other devices can always deploy.
    print(stage(sys.argv[1], {}))
