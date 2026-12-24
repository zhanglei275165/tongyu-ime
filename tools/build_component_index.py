# -*- coding: utf-8 -*-
"""
构建 U 模式部件组字索引 (component_index.bin)

数据来源：
  - chaizi-jt.txt / chaizi-ft.txt  (kfcd/chaizi, CC BY 3.0) —— 汉字拆字表
  - pinyin_simp.dict.yaml (Rime) —— 单字读音
  - 手工补充的纯符号部件称呼表

索引结构（小端二进制）：
  "TYCOMP01" + u32 partCount
  [ 每条: u16 lenPinyin + utf8 pinyin + u16 partCharCount + 每个 part u16 utf16le ]
  u32 charCount
  [ 每条: u16 char + u16 decompCount + 每个 decomp: u16 partCount + 每 part u16 utf16le ]
"""
import re, struct, sys, os
from collections import defaultdict

BASE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(BASE)
CHAIZI_JT = os.path.join(PROJ, 'data_src', 'chaizi', 'chaizi-jt.txt')
CHAIZI_FT = os.path.join(PROJ, 'data_src', 'chaizi', 'chaizi-ft.txt')
PINYIN = os.path.join(PROJ, 'data', 'RimeData', 'pinyin_simp.dict.yaml')
OUT = os.path.join(PROJ, 'build', 'RimeData', 'component_index.bin')
if len(sys.argv) > 1:
    OUT = os.path.abspath(sys.argv[1])

# 纯符号部件 / 常见称呼补充（微软拼音习惯）
EXTRA = {
    '钅': ['jin'], '钅'.strip(): ['jin'],
    '阝': ['fu', 'er'], '辶': ['zou', 'chuo'], '宀': ['bao', 'mian'],
    '艹': ['cao'], '氵': ['shui'], '扌': ['shou', 'ti'], '讠': ['yan'],
    '亻': ['ren'], '忄': ['xin'], '纟': ['si', 'jiao'], '冫': ['bing'],
    '冖': ['mi'], '廴': ['yin'], '彳': ['chi'], '勹': ['bao'],
    '匚': ['fang'], '冂': ['jiong'], '亠': ['tou'], '攵': ['wen'],
    '爫': ['zhao'], '灬': ['huo'], '疒': ['bing'], '衤': ['yi'],
    '礻': ['shi'], '⺮': ['zhu'], '⺾': ['cao'], '䒑': ['cao'],
    '一': ['yi'], '丨': ['shu', 'gun'], '丿': ['pie'], '乀': ['na'],
    '丶': ['dian'], '乙': ['yi'], '亅': ['shu'], '十': ['shi'],
    '丁': ['ding'], '刀': ['dao'], '力': ['li'], '又': ['you'],
    '匕': ['bi'], '匚': ['fang'], '几': ['ji'], '儿': ['er'],
    '床': ['chuang'], '广': ['guang'], '亡': ['wang'], '凡': ['fan'],
}

def load_pinyin():
    d = defaultdict(set)
    with open(PINYIN, encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if not line or line[0] in '#.':
                continue
            if ':' in line[:10] and not line.startswith('一'):
                continue
            parts = line.split('\t')
            if len(parts) < 2:
                continue
            w = parts[0]
            py = re.findall(r'[a-z]+', parts[1])
            if len(w) == 1 and py:
                d[w].update(py)
    return d

def load_chaizi(path):
    """返回 {字: [拆法列表]}, 每个拆法 = tuple(部件)"""
    d = defaultdict(list)
    with open(path, encoding='utf-8') as f:
        for line in f:
            parts = line.rstrip('\n').split('\t')
            if len(parts) < 2:
                continue
            ch = parts[0]
            for way in parts[1:]:
                segs = way.split()
                if not segs:
                    continue
                d[ch].append(tuple(segs))
    return d

def build():
    py = load_pinyin()
    for k, v in EXTRA.items():
        py[k].update(v)
    jt = load_chaizi(CHAIZI_JT)
    ft = load_chaizi(CHAIZI_FT)
    # 合并简繁拆字表（繁体做兜底，便于组合繁体字）
    allc = defaultdict(list)
    for ch, ways in ft.items():
        allc[ch].extend(ways)
    for ch, ways in jt.items():
        allc[ch].extend(ways)
    # 递归展开：若拆法中的部件本身可再拆，生成"扁平化"的深一层拆法。
    # 例：草=艹+早，早=日+十 => 额外存入 艹+日+十，支持 u'cao'ri'shi
    def expand(way, depth):
        if depth <= 0:
            return [way]
        out = [way]
        for i, part in enumerate(way):
            subs = allc.get(part, [])
            # 只展开"部件自身是单字符且被拆为2~3个更小部件"的情况
            if subs and len(part) == 1 and 2 <= len(subs[0]) <= 3:
                for sub in subs[:2]:
                    out.append(way[:i] + sub + way[i+1:])
        return out

    expanded = {}
    for ch, ways in allc.items():
        seen = set()
        result = []
        for w in ways:
            for e in expand(w, 1):
                if e not in seen:
                    seen.add(e); result.append(e)
        expanded[ch] = result[:16]
    allc = expanded

    # 拼音 -> 部件集合
    p2parts = defaultdict(set)
    for part, pys in py.items():
        for p in pys:
            # 只收录出现在拆字表里的部件，避免噪声
            if part in allc or len(part) == 1:
                p2parts[p].add(part)

    # ---- 写二进制 ----
    data = bytearray()
    data += b'TYCOMP01'
    data += struct.pack('<I', len(p2parts))
    for p in sorted(p2parts):
        parts = sorted(p2parts[p])
        pb = p.encode('utf-8')
        data += struct.pack('<H', len(pb)) + pb
        data += struct.pack('<H', len(parts))
        for pt in parts:
            wb = pt.encode('utf-16-le')
            data += struct.pack('<H', len(wb)//2) + wb
    data += struct.pack('<I', len(allc))
    for ch in sorted(allc):
        wb = ch.encode('utf-16-le')
        data += struct.pack('<H', len(wb)//2) + wb  # 用实际UTF-16单元数，代理对=2
        ways = allc[ch]
        data += struct.pack('<H', len(ways))
        for way in ways:
            data += struct.pack('<H', len(way))
            for pt in way:
                pb = pt.encode('utf-16-le')
                data += struct.pack('<H', len(pb)//2) + pb
    out_dir = os.path.dirname(OUT)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(OUT, 'wb') as f:
        f.write(data)
    print('写出', OUT, len(data), '字节')
    print('拼音键', len(p2parts), '可组字', len(allc))
    return allc, p2parts

if __name__ == '__main__':
    build()
