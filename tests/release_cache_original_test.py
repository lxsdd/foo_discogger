#!/usr/bin/env python3
"""Compile original row-cache/iterator flag/clear bodies with checked STL iterators.

Row display values and HWNDs are synthetic. This does not emulate GUI delivery.
"""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--utils-source', type=Path, default=ROOT / 'find_release_utils.h')
p.add_argument('--tree-header', type=Path, default=ROOT / 'find_release_tree.h')
p.add_argument('--compiler', choices=['g++', 'cl'], default='g++')
p.add_argument('--case', choices=['all', 'retention', 'bulk-clear', 'flags'], default='all')
a = p.parse_args()


def block(text, signature):
    start = text.index(signature)
    opening = text.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        if text[end] == '{':
            depth += 1
        elif text[end] == '}':
            depth -= 1
        end += 1
    return text[start:end]


utils = a.utils_source.read_text(encoding='utf-8-sig')
tree = a.tree_header.read_text(encoding='utf-8-sig')
aliases = re.search(r'typedef std::(?:unordered_map|map)<int, std::pair<row_col_data, flagreg>> cache_t;.*?typedef vec_t::iterator vec_iterator_t;', utils, re.S).group(0)
flags = block(utils, 'enum class NodeFlag') + ';'
getter = block(utils, 'bool GetCacheFlag(\n\t\tcache_iterator_t')
setter = block(utils, 'bool SetCacheFlag(cache_t::iterator&')
clear = block(tree, 'void bulk_Clear()')
source = r'''
#include <cassert>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
using HTREEITEM = void*;
#define INDEXTOSTATEIMAGEMASK(i) ((i) << 12)
static std::function<void()> destroying;
struct row_col_data { int id = -1; ~row_col_data() { if (destroying) destroying(); } };
struct flagreg { int ver; uint32_t flag; };
ALIASES
FLAGS
struct filter_cache {
    cache_t cache;
    int _ver = 0;
    GETTER
    SETTER
};
struct release_tree_cache {
    std::shared_ptr<vec_t> m_vec_ptr = std::make_shared<vec_t>();
    std::shared_ptr<filter_cache> m_cache_ptr = std::make_shared<filter_cache>();
    CLEAR
};
static unsigned checks = 0;
static void check(bool value) { assert(value); ++checks; }
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string mode = argv[1];
    if (mode == "all" || mode == "retention") {
        filter_cache c;
        c.cache.emplace(1, std::make_pair(row_col_data{71}, flagreg{0, 0}));
        vec_t visible{{c.cache.begin(), nullptr}};
        for (int i = 2; i < 2050; ++i)
            c.cache.emplace(i, std::make_pair(row_col_data{i}, flagreg{0, 0}));
        check(visible.front().first == c.cache.find(1));
        check(visible.front().first->second.first.id == 71);
    }
    if (mode == "all" || mode == "bulk-clear") {
        release_tree_cache c;
        auto& cache = c.m_cache_ptr->cache;
        cache.emplace(1, std::make_pair(row_col_data{71}, flagreg{0, 0}));
        c.m_vec_ptr->emplace_back(cache.begin(), nullptr);
        unsigned destroyed = 0;
        destroying = [&] { check(c.m_vec_ptr->empty()); ++destroyed; };
        c.bulk_Clear();
        destroying = {};
        check(destroyed == 1 && cache.empty() && c.m_vec_ptr->empty());
        c.bulk_Clear();
        check(cache.empty() && c.m_vec_ptr->empty());
    }
    if (mode == "all" || mode == "flags") {
        filter_cache c;
        auto missing = c.cache.end();
        bool value = true;
        check(!c.GetCacheFlag(missing, NodeFlag::filterok, &value) && !value);
        check(!c.GetCacheFlag(missing, NodeFlag::filterok, nullptr));
        int set = 1;
        check(!c.SetCacheFlag(missing, NodeFlag::filterok, &set) && set == 1);
        check(!c.SetCacheFlag(missing, NodeFlag::filterok, nullptr));
        auto invalid = c.cache.emplace(-1, std::make_pair(row_col_data{}, flagreg{0, 0})).first;
        value = true;
        check(!c.GetCacheFlag(invalid, NodeFlag::filterok, &value) && !value);
        check(!c.SetCacheFlag(invalid, NodeFlag::filterok, &set));
        auto valid = c.cache.emplace(1, std::make_pair(row_col_data{}, flagreg{0, 0})).first;
        check(!c.SetCacheFlag(valid, NodeFlag::filterok, nullptr));
        check(c.SetCacheFlag(valid, NodeFlag::filterok, &set));
        check(c.GetCacheFlag(valid, NodeFlag::filterok, &value) && value);
        check(c.GetCacheFlag(valid, NodeFlag::filterok, nullptr));
        ++c._ver;
        check(!c.GetCacheFlag(valid, NodeFlag::filterok, &value) && value);
        check(c.SetCacheFlag(valid, NodeFlag::filterok, &set));
        check(c.GetCacheFlag(valid, NodeFlag::filterok, &value) && value);
        set = -1;
        check(c.SetCacheFlag(valid, NodeFlag::filterok, &set) && set == 0);
        check(!c.GetCacheFlag(valid, NodeFlag::filterok, &value) && !value);
        set = -1;
        check(c.SetCacheFlag(valid, NodeFlag::filterok, &set) && set == 1);
        set = 0;
        check(c.SetCacheFlag(valid, NodeFlag::filterok, &set));
        check(!c.GetCacheFlag(valid, NodeFlag::filterok, &value) && !value);
    }
    std::cout << "RELEASE_CACHE_ORIGINAL=PASS checks=" << checks << " checked_iterators=1\n";
}
'''
for name, text in [('ALIASES', aliases), ('FLAGS', flags), ('GETTER', getter), ('SETTER', setter), ('CLEAR', clear)]:
    source = source.replace(name, text)
with tempfile.TemporaryDirectory(prefix='discogger-cache-original-') as tmp:
    cpp = Path(tmp) / 'cache.cpp'
    exe = Path(tmp) / ('cache.exe' if a.compiler == 'cl' else 'cache')
    cpp.write_text(source, encoding='utf-8')
    if a.compiler == 'cl':
        command = ['cl', '/nologo', '/std:c++17', '/EHsc', '/W4', '/WX', '/MTd', '/D_ITERATOR_DEBUG_LEVEL=2', str(cpp), '/Fe:' + str(exe), '/Fo:' + str(Path(tmp) / 'cache.obj')]
    else:
        command = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pedantic', '-O2', '-D_GLIBCXX_DEBUG', str(cpp), '-o', str(exe)]
    subprocess.run(command, cwd=tmp, check=True)
    subprocess.run([str(exe), a.case], cwd=tmp, check=True)
