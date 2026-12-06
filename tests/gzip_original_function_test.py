"""Compile the exact production myUncompress definition against system zlib.

Only SDK/PCH includes and dynamic-loader binding are supplied by the harness;
the decoder body is taken verbatim from utils.cpp, never reimplemented here.
The identical binary corpus also calls the linked component in native host QA.
"""
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def main():
    source = (ROOT / 'utils.cpp').read_text(encoding='utf-8')
    start = source.index('int myUncompress(')
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    definition = source[start:end]
    with tempfile.TemporaryDirectory(prefix='discogger-original-inflate-') as name:
        root = pathlib.Path(name)
        unit = root / 'original.cpp'
        unit.write_text('''#include <zlib.h>
#include <iostream>
#include "gzip_response_fixture.h"
static auto dllinflateInit2 = &inflateInit2_;
static auto dllinflate = &inflate;
static auto dllinflateEnd = &inflateEnd;
''' + definition + '''
int main() {
    try {
        const auto checks = run_gzip_response_fixture(myUncompress);
        if (checks != 12) return 2;
        Bytef input = 0, output = 0;
        uLongf length = 1;
        const auto init = dllinflateInit2;
        const auto run = dllinflate;
        const auto end = dllinflateEnd;
        dllinflateInit2 = nullptr;
        if (myUncompress(&output, &length, &input, 1) != Z_STREAM_ERROR) return 3;
        dllinflateInit2 = init;
        dllinflate = nullptr;
        if (myUncompress(&output, &length, &input, 1) != Z_STREAM_ERROR) return 4;
        dllinflate = run;
        dllinflateEnd = nullptr;
        if (myUncompress(&output, &length, &input, 1) != Z_STREAM_ERROR) return 5;
        dllinflateEnd = end;
        std::cout << "ORIGINAL_GZIP_RESPONSE=PASS checks=" << checks << " bindings=3" << '\\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\\n'; return 1;
    }
}
''', encoding='utf-8')
        binary = root / 'original-gzip-test'
        command = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pedantic',
                   '-O2', '-I', str(ROOT / 'tests'), str(unit), '-lz', '-o', str(binary)]
        subprocess.run(command, check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
