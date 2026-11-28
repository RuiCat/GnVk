#!/usr/bin/env python3
# tools/genStarCatalog.py — Yale Bright Star Catalog 5（公开域）→ src/graphics/starCatalogData.inc
#
# 来源：http://tdc-www.harvard.edu/catalogs/bsc5.dat.gz（2006-03-06 版，9110 行）。
# 许可：BSC5 为公开域数据（ADC/Strasbourg 分发口径），可内嵌再分发；来源 URL 保留于此。
# 用法：python3 tools/genStarCatalog.py <bsc5.dat> [--limit-mag 5.0] [--out src/graphics/starCatalogData.inc]
# 列宽（1-based，BSC5 格式说明）：RA(J2000) 76-83 = HHMMSS.s；Dec 84-90 = sDDMMSS；
#   Vmag 103-107 (F5.2)；B-V 109-113 (F5.2)。脚本用 Sirius/Vega/Polaris 三星校验列偏移。
import math
import sys

def parse(line):
    try:
        hr = int(line[0:4])
        ra_s = line[75:83]   # HHMMSS.s
        de_s = line[83:90]   # sDDMMSS
        vmag = float(line[102:107])
        bv = float(line[108:113])
        rah = int(ra_s[0:2]); ram = int(ra_s[2:4]); ras = float(ra_s[4:8])
        des = 1.0 if de_s[0] == '+' else -1.0
        ded = int(de_s[1:3]); dem = int(de_s[3:5]); dese = float(de_s[5:7])
        ra = (rah + ram / 60.0 + ras / 3600.0) * 15.0
        dec = des * (ded + dem / 60.0 + dese / 3600.0)
        return hr, ra, dec, vmag, bv
    except (ValueError, IndexError):
        return None

def main():
    src = sys.argv[1] if len(sys.argv) > 1 else '.local/bsc5.dat'
    limit = 5.0
    out = 'src/graphics/starCatalogData.inc'
    args = sys.argv[2:]
    for i, a in enumerate(args):
        if a == '--limit-mag': limit = float(args[i + 1])
        if a == '--out': out = args[i + 1]
    rows = []
    with open(src, encoding='ascii', errors='replace') as f:
        for line in f:
            if len(line) < 113: continue
            p = parse(line)
            if p: rows.append(p)
    by_hr = {r[0]: r for r in rows}
    # 校验：Sirius HR2491 V=-1.46 RA≈101.28° Dec≈-16.72°；Vega HR7001 V=0.03；Polaris HR424 Dec≈+89.26°
    checks = [(2491, -1.46, 101.28, -16.72), (7001, 0.03, 279.23, 38.78), (424, 2.02, 37.95, 89.26)]
    for hr, vm, ra, dec in checks:
        r = by_hr.get(hr)
        assert r, 'missing HR %d' % hr
        assert abs(r[3] - vm) < 0.02 and abs(r[1] - ra) < 0.15 and abs(r[2] - dec) < 0.15, \
            'column misalign: HR%d got %s' % (hr, r)
    sel = [r for r in rows if r[3] <= limit]
    sel.sort(key=lambda r: r[3])
    with open(out, 'w', encoding='utf-8') as f:
        f.write('// starCatalogData.inc — 由 tools/genStarCatalog.py 从 Yale BSC5 生成（公开域）。\n')
        f.write('// 来源 http://tdc-www.harvard.edu/catalogs/bsc5.dat.gz ；筛选 Vmag <= %.1f，共 %d 颗。\n' % (limit, len(sel)))
        f.write('// 字段：ra/dec = J2000 弧度，mag = 视星等，bv = B-V 色指数。不要手改；重新生成见脚本头。\n')
        f.write('static const sSTAR kStarCatalog[] = {\n')
        for hr, ra, dec, vm, bv in sel:
            f.write('    {%.7ff, %.7ff, %.2ff, %.2ff}, // HR %d\n' %
                    (math.radians(ra), math.radians(dec), vm, bv, hr))
        f.write('};\n')
    print('stars=%d (V<=%.1f) -> %s' % (len(sel), limit, out))

if __name__ == '__main__':
    main()
