#!/usr/bin/env python3
"""Verify the audited SDK transfer inputs independently of dependency staging."""
import argparse
from pathlib import Path
import subprocess

SDK_COMMIT = '31a35947a7527826c2199491692802e3ce3d8bd7'
SDK_TREE = '2ba8caeb73f72633ad7f60ee5f72ed8074a0eb17'
SDK_FILES = {
    'vendor/sdk/pfc/array.h': 'b95727c77073280f33761bd49f6431f047baa32c',
    'vendor/sdk/pfc/alloc.h': 'faa657e89e59ffffbd2958855a10deded2fe8a71',
    'vendor/sdk/pfc/primitives.h': 'c339a956a70acaad55c78344becf49876938585a',
}

# Exact prerequisite blobs at the unchanged 1.0.22.3 predecessor commit.
# Mirrors the original builder's six-file equality gate; no relaxed exception.
PREDECESSOR_FILES = {
    'scripts/probe-official-sdk.ps1': 'c8769684d6aac79f03457ff7f470d338a30f71cc',
    'scripts/diagnose-component-compile.ps1': 'bdfb8b8009884422227713c9c9de0aca1768e25b',
    'scripts/build-official-sdk-libs.ps1': 'd88487303e745d5fa82819551c3dc88b5dc899f7',
    'scripts/normalize-native-bitmaps.ps1': '5bcadf5bfe63c382ed28378580fee2c177d8264b',
    'sqlite3ren.h': '032c0157de76d6644c3f2e5d4a44532106f167cf',
    'foo_discogger.vcxproj': '3ae9bd330526c216a04f9942a3c79bef707a95af',
}


def verify_predecessor_inputs(checkout, pins):
    for path, expected in pins.items():
        observed = subprocess.run(['git', '-C', str(checkout), 'rev-parse', 'HEAD:' + path],
                                  check=True, capture_output=True, text=True).stdout.strip()
        if observed != expected:
            raise ValueError('Dependency preparation changed: ' + path)


def verify_checkout(checkout, commit, tree, pins):
    def git(*args):
        return subprocess.run(['git', '-C', str(checkout), *args], check=True,
                              capture_output=True, text=True).stdout.strip()

    if git('rev-parse', 'HEAD') != commit or git('rev-parse', 'HEAD:vendor/sdk') != tree:
        raise ValueError('Pinned SDK transfer commit/tree mismatch')
    for path, expected in pins.items():
        file = checkout / path
        if not file.is_file() or file.is_symlink():
            raise ValueError('Missing or unsafe SDK transfer file: ' + path)
        if git('rev-parse', 'HEAD:' + path) != expected:
            raise ValueError('SDK transfer source blob changed: ' + path)
        # Respect normal Git checkout line-ending conversion, but verify the
        # actual file consumed by staging, not merely the committed object.
        if git('hash-object', '--path=' + path, '--', path) != expected:
            raise ValueError('SDK transfer working copy changed: ' + path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('checkout', type=Path, nargs='?')
    parser.add_argument('--predecessor-inputs', type=Path)
    args = parser.parse_args()
    if (args.checkout is None) == (args.predecessor_inputs is None):
        parser.error('Provide exactly one SDK checkout or --predecessor-inputs checkout')
    if args.predecessor_inputs is not None:
        verify_predecessor_inputs(args.predecessor_inputs.resolve(), PREDECESSOR_FILES)
        print('DISCOGGER_PREDECESSOR_INPUT_PINS=PASS files=6')
    else:
        verify_checkout(args.checkout.resolve(), SDK_COMMIT, SDK_TREE, SDK_FILES)
        print('DISCOGGER_VERSION_TRANSFER_SDK_PINS=PASS files=3')


if __name__ == '__main__':
    main()
