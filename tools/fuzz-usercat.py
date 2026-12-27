"""电台表随机对拍：C 实现（uc_host） vs Python 参考实现（照同一套规则独立写一遍）。

规则来源（必须与 usercat.c 一致）：
  - group 数组/字符串（/ 或 ／ 切段），空段跳过，段名 trim（ASCII 空白 + U+3000）
  - 每级最多 48 字节 UTF-8 安全截断；超过 5 级用 '·' 并进第 5 级
  - 同名组按 strcasecmp（仅 ASCII 折叠）合并；组顺序 = 文件写入顺序
  - 台 seq = 全局读入顺序；组排序键 = 子树最小 seq
  - 同层归并：组的 minseq < 台的 seq 取组，否则取台
  - 文件名按字节序决定文件先后
  - name > 256 字节、url > 8192 字节 → 跳过（不再截断）；url 必须 http(s)

用法（在本目录的上一级，即 freedom-radio-app/ 下）：
    python tools/make-uc-host.py                 # 先编出 host 版 uc_host（见该脚本）
    python tools/fuzz-usercat.py 400             # 跑 400 轮，0 不一致才过

改 usercat.c 的任何规则，都要同轮改这里的参考实现 —— 否则这条测试就失去意义。
"""
import io, json, os, random, re, subprocess, sys, shutil

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)                      # freedom-radio-app/
HOST = os.environ.get('FR_UC_HOST', os.path.join(APP, 'build', 'out', 'uc_host.exe'))
WORK = os.path.join(APP, 'build', 'fuzz')

LV, SEG = 5, 49
NAMEMAX, URLMAX = 256, 8192
INT_MAX = 2**31 - 1


# ---------------- Python 参考实现 ----------------

# 台单里只认 name / url / group：老文件带的 codec / bitrate 属于未知字段，直接忽略
# （编码与码率由 app 从流里自己读，C 侧不解析这两项）。


def cut8(b, cap):
    if len(b) <= cap:
        return b
    i = cap
    while i > 0 and (b[i] & 0xC0) == 0x80:
        i -= 1
    return b[:i]


def trim8(s):
    while True:
        t = s.lstrip(' \t\r\n')
        if t.startswith('\u3000'):
            s = t[1:]
            continue
        s = t
        break
    while True:
        t = s.rstrip(' \t\r\n')
        if t.endswith('\u3000'):
            s = t[:-1]
            continue
        s = t
        break
    return s


def trim_tail8(t):
    """cut8 截断后可能露出尾巴空白，与 C 的 trim_tail8 对齐"""
    return t.rstrip(' \t\r\n\u3000')


def push_seg(segs, raw):
    t = trim8(raw)
    if not t:
        return
    if len(segs) >= LV:
        dst = segs[LV - 1]
        if len(dst.encode()) + 3 >= SEG:
            return
        merged = dst + '\u00b7' + t
        segs[LV - 1] = trim_tail8(cut8(merged.encode(), SEG - 1).decode())
        return
    segs.append(trim_tail8(cut8(t.encode(), SEG - 1).decode()))


def split_group(s):
    """整段切开交给 push_seg 截断 —— 在切开时就截到 24 字节会少留一个字，
    与 C 的 split_group 不一致（C 先收满整段再统一按 UTF-8 边界截）。"""
    segs = []
    cur = []
    for ch in s:
        if ch in ('/', '\uff0f'):
            push_seg(segs, ''.join(cur))
            cur = []
            continue
        cur.append(ch)
    if cur:
        push_seg(segs, ''.join(cur))
    return segs


class Node:
    __slots__ = ('name', 'parent', 'kids', 'items', 'minseq', 'count')

    def __init__(self, name, parent):
        self.name = name
        self.parent = parent
        self.kids = []
        self.items = []
        self.minseq = INT_MAX
        self.count = 0


def group_key(s):
    return s.encode().lower()          # strcasecmp：只折叠 ASCII 字母


def build(files):
    root = Node('', None)
    nitem = 0
    skipped = 0

    def find_child(nd, name):
        for c in nd.kids:
            if group_key(c.name) == group_key(name):
                return c
        return None

    def resolve(segs):
        cur = root
        for s in segs:
            c = find_child(cur, s)
            if c is None:
                c = Node(s, cur)
                cur.kids.append(c)
            cur = c
        return cur

    for name, data in files:
        for st in data.get('stations', []):
            nm = trim8(st.get('name') or '')
            url = trim8(st.get('url') or '')
            if not nm or not url:
                skipped += 1
                continue
            if not (url.lower().startswith('http://') or url.lower().startswith('https://')):
                skipped += 1
                continue
            if len(nm.encode()) > NAMEMAX or len(url.encode()) > URLMAX:
                skipped += 1                  # 超长是跳过，不是截断
                continue
            g = st.get('group')
            if isinstance(g, list):
                segs = []
                for part in g:
                    push_seg(segs, str(part))
            elif isinstance(g, str):
                segs = split_group(g)
            else:
                segs = []
            nd = resolve(segs)
            item = {
                'name': nm,
                'url': url,
                'seq': nitem,
            }
            nd.items.append(item)
            nitem += 1

    def finalize(nd):
        if nd.items:
            nd.minseq = nd.items[0]['seq']
            nd.count = len(nd.items)
        for k in nd.kids:
            finalize(k)
            if k.minseq < nd.minseq:
                nd.minseq = k.minseq
            nd.count += k.count

    finalize(root)
    return root, nitem, skipped


def dump(root):
    out = []

    def rec(nd, depth):
        pad = ' ' * min(depth * 2, 20)
        if nd is not root:
            key = -1 if nd.minseq == INT_MAX else nd.minseq
            out.append('[user] %s+ %s  (%d 台, key=%d)' % (pad, nd.name, nd.count, key))
        # 同层归并：子组按 minseq（稳定），台按 seq
        kids = sorted(nd.kids, key=lambda k: k.minseq)
        it = 0
        ki = 0
        while ki < len(kids) or it < len(nd.items):
            if ki >= len(kids):
                take_grp = False
            elif it >= len(nd.items):
                take_grp = True
            else:
                take_grp = kids[ki].minseq < nd.items[it]['seq']
            if take_grp:
                rec(kids[ki], depth + 1)
                ki += 1
            else:
                it2 = nd.items[it]
                out.append('[user] %s  · %s  seq=%d' % (pad, it2['name'], it2['seq']))
                it += 1

    rec(root, 0)
    return out


# ---------------- 随机输入 ----------------

ZH = ['北京', '音乐', '爵士', '古典', '冷门', '新闻', '国际', '亚洲', '日本', '大洋洲',
      '澳大利亚', '评书', '交通', '外语', '经济', '体育', '戏曲', '民族', '摇滚', '电子',
      '我的', '深夜', '清晨', '电台', '之声', '广播']
EN = ['Jazz', 'Lo-Fi', 'BBC', 'Radio 1', 'FIP', 'KEXP', 'NPR', 'Groove Salad',
      'Chillout', 'Deep House', 'Classic', 'Talk', 'World', 'News']
SEPS = ['/', '\uff0f']


def rand_name(rng, long_ok=True):
    n = rng.randint(1, 3)
    parts = []
    for _ in range(n):
        parts.append(rng.choice(ZH) if rng.random() < 0.5 else rng.choice(EN))
    s = rng.choice(['', ' ']).join(parts)
    if long_ok and rng.random() < 0.08:
        s = s + ' ' + ''.join(rng.choice(ZH) for _ in range(rng.randint(6, 14)))
    return s


def rand_group(rng):
    r = rng.random()
    if r < 0.05:
        return []                       # 空数组 = 根层
    depth = rng.choice([0, 1, 1, 2, 2, 3, 3, 4, 5, 6, 7])
    if depth == 0:
        return None                     # 省略 group = 根层
    segs = []
    for _ in range(depth):
        s = rand_name(rng, long_ok=False)
        if rng.random() < 0.12:
            s = ' ' + s + ' '           # 前后空格要 trim
        if rng.random() < 0.10:
            s = s.upper()               # 大小写合并
        if rng.random() < 0.08:
            s = s + '一二三四五六七八九十甲乙丙丁戊己庚辛'   # 逼出 48 字节截断
        segs.append(s)
    if rng.random() < 0.20:
        return rng.choice(SEPS).join(segs)   # 字符串写法
    return segs


def rand_url(rng, i):
    r = rng.random()
    if r < 0.04:
        return 'rtsp://x/%d' % i         # 协议不支持
    if r < 0.06:
        return ''                        # 空 url
    scheme = 'https' if rng.random() < 0.6 else 'http'
    return '%s://%s/%d.mp3?x=%d' % (scheme, rng.choice(['a.example', '127.0.0.1:8000', 'stream.test']), i,
                                    rng.randint(0, 999))


def gen_round(rng):
    files = []
    nf = rng.randint(1, 3)
    names = ['01-a.json', '02-b.json', 'zz-c.json'][:nf]
    n = 0
    for fn in names:
        sts = []
        for _ in range(rng.randint(0, 18)):
            n += 1
            st = {'name': rand_name(rng), 'url': rand_url(rng, n)}
            g = rand_group(rng)
            if g is not None:
                st['group'] = g
            if rng.random() < 0.25:
                # 老文件里的 codec / bitrate 现在算未知字段，必须被忽略而不是报错
                st['bitrate'] = rng.choice([64, 96, 128, '128', '128 kbps'])
            if rng.random() < 0.10:
                st['codec'] = rng.choice(['mp3', 'aac', 'ogg'])
            if rng.random() < 0.05:
                st['extra'] = {'nested': [1, 2, 3], 'ok': True}
            if rng.random() < 0.03:
                st['note'] = 'a "quoted" word, and \\ backslash'
            sts.append(st)
        files.append((fn, {'v': 1, 'stations': sts}))
    return files


# ---------------- 跑一轮 ----------------

def run_c(dirpath):
    p = subprocess.run([HOST, dirpath], capture_output=True)
    if p.returncode != 0:
        return None, p
    txt = p.stdout.decode('utf-8', 'replace')
    lines = []
    for ln in txt.splitlines():
        if ln.startswith('[user] ') and ('+ ' in ln or '\u00b7 ' in ln):
            lines.append(ln)
    return lines, p


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 120
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    os.makedirs(WORK)
    bad = 0
    for i in range(rounds):
        rng = random.Random(1000 + i)
        files = gen_round(rng)
        d = os.path.join(WORK, 'r%03d' % i)
        os.makedirs(d)
        for fn, data in files:
            io.open(os.path.join(d, fn), 'w', encoding='utf-8', newline='\n').write(
                json.dumps(data, ensure_ascii=False, indent=1))

        got, proc = run_c(d)
        root, nitem, skipped = build(files)
        want = dump(root)

        if got is None:
            print('ROUND %d: 进程退出码 %d' % (i, proc.returncode))
            print(proc.stderr.decode('utf-8', 'replace')[-800:])
            bad += 1
            continue
        if got != want:
            bad += 1
            print('ROUND %d: 不一致（期望 %d 行 / 实得 %d 行） 目录 %s' %
                  (i, len(want), len(got), d))
            for k in range(max(len(want), len(got))):
                a = want[k] if k < len(want) else '<缺>'
                b = got[k] if k < len(got) else '<缺>'
                if a != b:
                    print('  第 %d 行' % k)
                    print('   期望 ' + a)
                    print('   实得 ' + b)
                    break
            if bad >= 5:
                print('连续多轮失败，停在这里')
                break

    print('完成 %d 轮，不一致 %d 轮' % (rounds, bad))
    return 0 if bad == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
