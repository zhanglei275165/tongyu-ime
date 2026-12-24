# -*- coding: utf-8 -*-
"""把《字彙》明本条目 CSV 抽成输入法可快速查询的二进制索引。

输出 zihui_index.bin 格式（小端）：
  magic  'TYZIHUI1' (8 bytes)
  u32    entryCount
  每条 entry（按字头 Unicode 码点升序，同字头内按可信度 高>中>低）：
    u16    headLen (wchar_t 个数)
    wchar  head[headLen]        UTF-16LE
    u16    fanqieLen
    wchar  fanqie[]             反切（顿号连接，截断到 200 字）
    u16    zhuyinLen
    wchar  zhuyin[]             直音
    u16    radicalLen
    wchar  radical[]            部首
    u8     trust (0=高 1=中 2=低)
    u8     setId (子集=1 丑=2 寅=3 卯=4 辰=5 巳=6 午=7 未=8 申=9 酉=10 戌=11 亥=12)
    u16    defLen
    wchar  def[]                释义原文（截断到 600 字）
查询：按码点二分，找到同字头的多条，取前若干条显示。
"""
import csv, struct, sys, os

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(_ROOT, 'data_src', 'zihui', 'zihui_ming_entries.csv')
OUT = os.path.join(_ROOT, 'build', 'RimeData', 'zihui_index.bin')
if len(sys.argv) > 1:
    SRC = os.path.abspath(sys.argv[1])
if len(sys.argv) > 2:
    OUT = os.path.abspath(sys.argv[2])
MAX_PER_HEAD = 3
MAX_DEF = 600
MAX_FQ = 200

SET_MAP = {'子集':1,'丑集':2,'寅集':3,'卯集':4,'辰集':5,'巳集':6,
           '午集':7,'未集':8,'申集':9,'酉集':10,'戌集':11,'亥集':12}
TRUST_MAP = {'高':0,'中':1,'低':2}

def w(s):
    s = (s or '')[:MAX_DEF]
    return s

def enc_str(s):
    b = s.encode('utf-16le', errors='ignore')
    return struct.pack('<H', len(b)//2) + b

def main():
    out_dir = os.path.dirname(OUT)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    csv.field_size_limit(10**9)
    buckets = {}
    with open(SRC, encoding='utf-8-sig', newline='') as f:
        r = csv.reader(f)
        next(r)
        for row in r:
            if len(row) < 8: continue
            head, radical, ji, chapter, fanqie, zhuyin, definition, trust = row[:8]
            if len(head) != 1: continue
            try: t = TRUST_MAP.get(trust, 2)
            except Exception: t = 2
            rec = {
                'head': head[0],
                'fanqie': fanqie[:MAX_FQ],
                'zhuyin': zhuyin[:MAX_FQ],
                'radical': radical,
                'trust': t,
                'set': SET_MAP.get(ji, 0),
                'def': w(definition),
            }
            buckets.setdefault(head[0], []).append(rec)

    # 每个字头内排序：可信度高优先，其次释义长（信息多）
    for k in buckets:
        buckets[k].sort(key=lambda x: (x['trust'], -len(x['def'])))
        buckets[k] = buckets[k][:MAX_PER_HEAD]

    heads = sorted(buckets.keys(), key=ord)
    out = bytearray()
    out += b'TYZIHUI1'
    total = sum(len(buckets[h]) for h in heads)
    out += struct.pack('<I', total)
    for h in heads:
        for rec in buckets[h]:
            out += enc_str(rec['head'])
            out += enc_str(rec['fanqie'])
            out += enc_str(rec['zhuyin'])
            out += enc_str(rec['radical'])
            out += bytes([rec['trust'], rec['set']])
            out += enc_str(rec['def'])

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'wb') as f:
        f.write(out)
    print('字头数:', len(heads), '条目数:', total, '文件字节:', len(out))
    print('输出:', OUT)

if __name__ == '__main__':
    main()
