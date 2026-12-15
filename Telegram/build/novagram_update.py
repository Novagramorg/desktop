'''
Novagram in-app update feed: https://novagram.org/updates/win64.json

  python novagram_update.py keygen KEY.pem
  python novagram_update.py sign KEY.pem INSTALLER.exe VERSION OUT.json

The client trusts the feed only if its Ed25519 signature matches the public
key compiled into fenix/app_update.cpp, then checks the installer's size and
SHA-256 against the signed values. Keep KEY.pem outside of any repository.
Requires: python -m pip install cryptography
'''
import base64
import hashlib
import json
import os
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

URL_BASE = 'https://novagram.org/downloads/novagram'
PLATFORM = 'win64'


def version_code(version):
    parts = [int(part) for part in version.split('.')]
    if len(parts) != 3 or any(part < 0 or part > 999 for part in parts):
        raise SystemExit(f'Bad version "{version}", expected X.Y.Z')
    return parts[0] * 1000000 + parts[1] * 1000 + parts[2]


def signed_text(code, size, sha256):
    return f'novagram-update\n{PLATFORM}\n{code}\n{size}\n{sha256}\n'.encode()


def public_key_base64(private_key):
    raw = private_key.public_key().public_bytes(
        serialization.Encoding.Raw,
        serialization.PublicFormat.Raw)
    return base64.b64encode(raw).decode()


def load_key(path):
    with open(path, 'rb') as f:
        return serialization.load_pem_private_key(f.read(), password=None)


def keygen(path):
    if os.path.exists(path):
        raise SystemExit(f'{path} already exists, refusing to overwrite it.')
    key = Ed25519PrivateKey.generate()
    pem = key.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.NoEncryption())
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, 'xb') as f:
        f.write(pem)
    print('Public key:', public_key_base64(key))


def sign(key_path, installer, version, out):
    key = load_key(key_path)
    digest = hashlib.sha256()
    size = 0
    with open(installer, 'rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            digest.update(chunk)
            size += len(chunk)
    sha256 = digest.hexdigest()
    code = version_code(version)
    signature = key.sign(signed_text(code, size, sha256))
    feed = {
        'version': version,
        'code': code,
        'url': f'{URL_BASE}/{version}/{os.path.basename(installer)}',
        'size': size,
        'sha256': sha256,
        'signature': base64.b64encode(signature).decode(),
    }
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(feed, f, indent=2)
        f.write('\n')
    print(json.dumps(feed, indent=2))
    print('Public key:', public_key_base64(key))


def main(args):
    if len(args) == 2 and args[0] == 'keygen':
        keygen(args[1])
    elif len(args) == 5 and args[0] == 'sign':
        sign(*args[1:])
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
