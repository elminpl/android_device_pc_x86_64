"""Host regression test for developer patch filesystem metadata and package integrity."""
import json
import os
import subprocess
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace

import make_update

FEATURES = set(
    'ext_attr dir_index filetype extent sparse_super large_file huge_file '
    'uninit_bg dir_nlink extra_isize'.split()
)
ENV = {**os.environ, 'LC_ALL': 'C', 'PAGER': 'cat', 'DEBUGFS_PAGER': 'cat'}
ROOT = b'u:object_r:rootfs:s0\0'
SYSTEM = b'u:object_r:system_file:s0\0'
VENDOR = b'u:object_r:vendor_configs_file:s0\0'


def run(*args, input=None):
    return subprocess.run(
        [str(arg) for arg in args], input=input, capture_output=True,
        check=True, env=ENV,
    ).stdout


class DeveloperOverlayTest(unittest.TestCase):
    def test_signed_patch_metadata_and_contents(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            base_tree = tmp / 'base-tree'
            etc = base_tree / 'system/vendor/etc'
            etc.mkdir(parents=True)
            rel = 'system/vendor/etc/existing.txt'
            new = 'system/vendor/etc/new.txt'
            (base_tree / rel).write_bytes(b'old\n')
            (base_tree / 'system/build.prop').write_text(
                'ro.system.build.date.utc=1798243269\n'
                'ro.system.build.fingerprint=test/fingerprint\n'
            )
            base = tmp / 'base.img'
            run('mke2fs', '-q', '-t', 'ext4', '-b', '4096', '-I', '256',
                '-O', 'none,' + ','.join(sorted(FEATURES)),
                '-E', 'no_copy_xattrs', '-d', base_tree, base, '16M')
            labels = {
                '/': ROOT, '/system': SYSTEM, '/system/vendor': SYSTEM,
                '/system/vendor/etc': VENDOR, '/' + rel: VENDOR,
            }
            commands = []
            for i, (entry, label) in enumerate(labels.items()):
                raw = tmp / f'base-label-{i}'
                raw.write_bytes(label)
                commands.extend([
                    f'set_inode_field "{entry}" uid 0',
                    f'set_inode_field "{entry}" gid 0',
                    f'ea_set -f "{raw}" "{entry}" security.selinux',
                ])
            commands.extend([
                f'set_inode_field "/{rel}" uid 1234',
                f'set_inode_field "/{rel}" gid 2345',
                f'set_inode_field "/{rel}" mode 0100640',
            ])
            run('debugfs', '-w', '-f', '-', base,
                input=('\n'.join(commands) + '\n').encode())
            base_info = make_update.describe(base)

            product = tmp / 'product'
            (product / rel).parent.mkdir(parents=True)
            (product / rel).write_bytes(b'replacement\n')
            (product / new).write_bytes(b'new\n')
            (product / new).chmod(0o644)
            os.setxattr(product / rel, 'user.host_only', b'do not ship')
            work = tmp / 'work'
            work.mkdir()
            # Simulate the shared, idmapped Linux home's inherited ACL.
            run('setfacl', '-m', 'd:u:12345:rwx', work)
            self.assertIn(b'user:12345:rwx', run('getfacl', '-cp', work))

            key, pub = tmp / 'key.pem', tmp / 'public.pem'
            run('openssl', 'genpkey', '-algorithm', 'RSA', '-pkeyopt',
                'rsa_keygen_bits:2048', '-out', key)
            run('openssl', 'pkey', '-in', key, '-pubout', '-out', pub)
            args = SimpleNamespace(
                base=base, file=[rel, new], remove=[], kernel=None,
                initrd=False, bootloader=False, version='test',
                name='developer-overlay-test', description='Regression test',
            )
            with patch.object(make_update, 'PRODUCT', product):
                manifest = make_update.build_patch(args, None, work)
            package = tmp / 'patch.tar'
            make_update.write_package(package, manifest, work, key)

            with tarfile.open(package) as archive:
                self.assertEqual(archive.getnames(), [
                    'manifest.json', 'manifest.sig', 'overlay.img.zst',
                ])
                for member in archive.getmembers():
                    self.assertEqual((member.uid, member.gid, member.mode), (0, 0, 0o644))
                for name in archive.getnames():
                    (tmp / name).write_bytes(archive.extractfile(name).read())
            self.assertEqual(json.loads((tmp / 'manifest.json').read_bytes()), manifest)
            self.assertEqual(manifest['build'], '1798243269')
            self.assertEqual(manifest['fingerprint'], 'test/fingerprint')
            self.assertEqual(manifest['type'], 'patch')
            self.assertIn(b'Verified OK', run(
                'openssl', 'dgst', '-sha256', '-verify', pub,
                '-signature', tmp / 'manifest.sig', tmp / 'manifest.json',
            ))

            packed = tmp / 'overlay.img.zst'
            image = tmp / 'verified.img'
            entry = manifest['files'][0]
            self.assertEqual(entry['role'], 'overlay')
            self.assertEqual(make_update.describe(packed),
                             {k: entry[k] for k in ('size', 'sha256')})
            run('zstd', '-d', '-q', '-o', image, packed)
            self.assertEqual(make_update.describe(image), {
                'size': entry['image_size'], 'sha256': entry['image_sha256'],
            })
            self.assertNotEqual(image.stat().st_size % make_update.INSTALLER_BUFFER, 0)
            run('e2fsck', '-fn', image)
            info = dict(line.split(':', 1) for line in
                        run('dumpe2fs', '-h', image).decode().splitlines() if ':' in line)
            self.assertEqual(set(info['Filesystem features'].split()), FEATURES)
            self.assertEqual(info['Block size'].strip(), '4096')
            self.assertEqual(info['Inode size'].strip(), '256')

            for i, (path, expected) in enumerate({**labels, '/' + new: VENDOR}.items()):
                with self.subTest(path=path):
                    attrs = run('debugfs', '-R', f'ea_list "{path}"', image)
                    self.assertNotIn(b'system.posix_acl_', attrs)
                    self.assertNotIn(b'user.host_only', attrs)
                    raw = tmp / f'verified-label-{i}'
                    run('debugfs', '-R', f'ea_get -f "{raw}" "{path}" security.selinux', image)
                    self.assertEqual(raw.read_bytes(), expected)
            stats = make_update.read_stats(image, ['/' + rel, '/' + new])
            self.assertEqual(stats['/' + rel], {'uid': '1234', 'gid': '2345', 'mode': '0100640'})
            self.assertEqual(stats['/' + new], {'uid': '0', 'gid': '0', 'mode': '0100644'})
            self.assertEqual(run('debugfs', '-R', f'cat /{rel}', image), b'replacement\n')
            self.assertEqual(run('debugfs', '-R', f'cat /{new}', image), b'new\n')
            self.assertEqual(make_update.describe(base), base_info)


if __name__ == '__main__':
    unittest.main()
