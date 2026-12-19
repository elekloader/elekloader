"""Packaging must reject bad snapshots without breaking the rest of Pages."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'packaging'))
import taktone


class SnapshotTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.web = Path(tmp.name)
        self.folder = self.web / 'taktone'
        self.folder.mkdir()
        self.site = {'index.html': b'keep'}
        data = io.BytesIO()
        with zipfile.ZipFile(data, 'w') as z:
            for name in ('browser_bridge.py', 'convert.py', 'source/LICENSE',
                         'tooling/elekloader-upstream/LICENSE', 'tooling/elekloader-upstream/NOTICE'):
                z.writestr('core/internal/' + name, 'raise AssertionError("must never run")')
        raw = data.getvalue()
        (self.folder / 'core.zip').write_bytes(raw)
        self.lock = dict(revision='1' * 40, sha256=hashlib.sha256(raw).hexdigest(),
                         compatibility=dict(schema=1, spans={}))
        (self.folder / 'snapshot.json').write_text(json.dumps(self.lock))

    def fails_closed(self, reason):
        with self.assertRaisesRegex(ValueError, reason):
            taktone.stage(self.web, self.site)
        self.assertIsNone(taktone.optional_stage(self.web, self.site))
        self.assertEqual(self.site, {'index.html': b'keep'})

    def test_mismatched_regions(self):
        self.fails_closed('spans')

    def test_corrupt_archive(self):
        (self.folder / 'core.zip').write_bytes(b'changed')
        self.fails_closed('archive')

    def test_missing_archive(self):
        (self.folder / 'core.zip').unlink()
        self.assertIsNone(taktone.optional_stage(self.web, self.site))
        self.assertEqual(self.site, {'index.html': b'keep'})
