#!/usr/bin/env python3
"""Compile actual visible artwork lookup methods with synthetic SDK rows."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT/'track_matching_dialog_presenter.cpp')
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
p.add_argument('--case', choices=['all', 'reorder'], default='all')
a = p.parse_args()
text = a.source.read_text(encoding='utf-8-sig')
def method(signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        if text[end] == '{': depth += 1
        elif text[end] == '}': depth -= 1
        end += 1
    return text[start:end]
bodies = '\n'.join(method(s) for s in (
    'void discogs_artwork_presenter::GetAreAlbumMask(',
    'art_src discogs_artwork_presenter::get_vimages_src_type_at_pos(',
    'size_t discogs_artwork_presenter::get_ndx_at_pos('))
source = r'''
#include <cassert>
#include <cstddef>
#include <iostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>
using std::size_t;
constexpr size_t pfc_infinite = ~size_t(0);
enum class art_src {unknown, alb, art};
using ndx_image_t=std::pair<int,int>;
using getimages_t=std::vector<std::pair<ndx_image_t,int>>;
using getimages_it=getimages_t::iterator;
using V=std::variant<int,double,std::pair<size_t,getimages_it>>;
struct bit_array_bittable {
    std::vector<bool> bits;
    void resize(size_t n){bits.resize(n);}
    void set(size_t i,bool b){bits.at(i)=b;}
};
struct discogs_artwork_presenter {
    getimages_t m_vimages;
    std::vector<V> m_lvimages;
    void GetAreAlbumMask(bit_array_bittable&);
    art_src get_vimages_src_type_at_pos(size_t);
    size_t get_ndx_at_pos(size_t);
};
BODIES
int main(int argc,char** argv){
    assert(argc==2);const std::string mode=argv[1];
    unsigned checks=0;
    const auto check=[&](bool ok){assert(ok);++checks;};
    discogs_artwork_presenter p;
    p.m_vimages={{{1,100},0},{{1,101},0},{{2,102},0}};
    for(size_t i=0;i<3;++i) p.m_lvimages.emplace_back(std::make_pair(i,p.m_vimages.begin()+i));
    bit_array_bittable mask;
    p.GetAreAlbumMask(mask);check(mask.bits==std::vector<bool>({true,true,false}));
    std::swap(p.m_lvimages[0],p.m_lvimages[2]);
    p.GetAreAlbumMask(mask);check(mask.bits==std::vector<bool>({false,true,true}));
    if(mode=="reorder") return 0;
    check(p.get_ndx_at_pos(0)==2 && p.get_vimages_src_type_at_pos(0)==art_src::art);
    p.m_lvimages.erase(p.m_lvimages.begin()+1);
    p.GetAreAlbumMask(mask);check(mask.bits==std::vector<bool>({false,true}));
    check(p.get_ndx_at_pos(1)==0 && p.get_vimages_src_type_at_pos(1)==art_src::alb);
    check(p.get_vimages_src_type_at_pos(2)==art_src::unknown);
    check(p.get_ndx_at_pos(2)==pfc_infinite);
    p.m_lvimages[0]=42;check(p.get_ndx_at_pos(0)==pfc_infinite);
    p.GetAreAlbumMask(mask);check(mask.bits==std::vector<bool>({false,true}));
    p.m_lvimages[0]=std::make_pair(size_t(9),p.m_vimages.begin());check(p.get_ndx_at_pos(0)==pfc_infinite);
    p.m_lvimages[0]=std::make_pair(size_t(0),p.m_vimages.end());check(p.get_ndx_at_pos(0)==pfc_infinite);
    p.m_vimages[0].first.first=99;check(p.get_vimages_src_type_at_pos(1)==art_src::unknown);
    p.m_lvimages.clear();p.GetAreAlbumMask(mask);check(mask.bits.empty());
    check(p.get_ndx_at_pos(0)==pfc_infinite);
    std::cout<<"ARTWORK_VISIBLE_ORIGINAL=PASS checks="<<checks<<'\n';
}
'''.replace('BODIES',bodies)
with tempfile.TemporaryDirectory(prefix='discogger-art-visible-') as tmp:
    cpp=Path(tmp)/'art.cpp';exe=Path(tmp)/('art.exe' if a.compiler=='cl' else 'art')
    cpp.write_text(source)
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'art.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe),a.case],cwd=tmp,check=True)
