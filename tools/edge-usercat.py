"""电台表边界专项：把「规格允许的极端写法」一个个造出来，看解析器崩不崩、计数对不对。

为什么要有这个：随机对拍（fuzz-usercat.py）擅长抓"两种实现理解不一致"，
但不保证覆盖到每一条上限的**边界点**（48 vs 49 字节、5 级 vs 7 级、256 vs 257…）。
这里按上限逐条打点，跑的是 ASan+UBSan 版，任何越界/未定义行为都会当场报错。

用法（在 freedom-radio-app/ 下）：
    python tools/make-uc-host.py --asan      # 编 build/out/uc_host_asan.exe
    python tools/edge-usercat.py

每个场景独立目录、独立进程，互不污染。
"""
import io
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
HOST = os.environ.get('FR_UC_HOST', os.path.join(APP, 'build', 'out', 'uc_host_asan.exe'))
WORK = os.path.join(APP, 'build', 'edge')

A48 = 'A' * 48
A49 = 'A' * 49
CN16 = '亚' * 16          # 48 字节
CN17 = '亚' * 17          # 51 字节


def run(files):
    """files: [(文件名, 对象 or 原始字符串)]，返回 (统计 dict, stdout 全文, stderr)"""
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    os.makedirs(WORK)
    for fn, body in files:
        text = body if isinstance(body, str) else json.dumps(body, ensure_ascii=False)
        with io.open(os.path.join(WORK, fn), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    p = subprocess.run([HOST, WORK], capture_output=True)
    out = p.stdout.decode('utf-8', 'replace')
    err = p.stderr.decode('utf-8', 'replace')
    stat = {}
    for line in out.splitlines():
        if line.startswith('load='):
            for kv in line.split():
                if '=' in kv:
                    k, v = kv.split('=', 1)
                    stat[k] = v
        elif line.startswith('[user]') and 'groups=' in line:
            # 这一行才是真组数（上面的 nodes 含根节点，容易数错）
            for kv in line.split():
                if kv.startswith('groups='):
                    stat['groups'] = kv.split('=', 1)[1]
    return stat, out, err, p.returncode


CASES = []


def case(name, files, expect, must_contain=None):
    """expect: 统计字段期望值（字符串比较）；'nodes' 在这里按「组数」写，自动对到 groups。
    must_contain: dump 里必须出现的片段"""
    CASES.append((name, files, expect, must_contain or []))


S = 'stations'

# ---- 结构边界 ----
case('01 空数组', [('a.json', {S: []})], {'items': '0', 'nodes': '0', 'skipped': '0'})
case('02 根层直接放台', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1'}]})],
     {'items': '1', 'nodes': '0'})
case('03 恰好 5 级', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1',
                                    'group': ['a', 'b', 'c', 'd', 'e']}]})],
     {'items': '1', 'nodes': '5'})
case('04 7 级压成 5', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1',
                                    'group': ['a', 'b', 'c', 'd', 'e', 'f', 'g']}]})],
     {'items': '1', 'nodes': '5'}, ['e·f·g'])
case('05 组名 48 字节', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': [A48]}]})],
     {'items': '1', 'nodes': '1'}, [A48])
case('06 组名 49 字节截断', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': [A49]}]})],
     {'items': '1', 'nodes': '1'})
case('07 中文组名 17 字截到 16', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': [CN17]}]})],
     {'items': '1', 'nodes': '1'}, [CN16])
case('08 台名 256 字节', [('a.json', {S: [{'name': 'N' * 256, 'url': 'http://x/1'}]})],
     {'items': '1', 'skipped': '0', 'toolong': '0'})
case('09 台名 257 字节跳过', [('a.json', {S: [{'name': 'N' * 257, 'url': 'http://x/1'}]})],
     {'items': '0', 'skipped': '1', 'toolong': '1'})
case('10 链接 8192 保留', [('a.json', {S: [{'name': 'A',
                                        'url': 'http://h/' + 'u' * (8192 - 9)}]})],
     {'items': '1', 'skipped': '0'})
case('11 链接 8193 跳过', [('a.json', {S: [{'name': 'A',
                                        'url': 'http://h/' + 'u' * (8193 - 9)}]})],
     {'items': '0', 'skipped': '1', 'toolong': '1'})
case('12 非 http 跳过', [('a.json', {S: [{'name': 'A', 'url': 'ftp://x/1'}]})],
     {'items': '0', 'skipped': '1'})
case('13 缺 url 跳过', [('a.json', {S: [{'name': 'A'}]})], {'items': '0', 'skipped': '1'})
case('14 缺 name 跳过', [('a.json', {S: [{'url': 'http://x/1'}]})], {'items': '0', 'skipped': '1'})

# ---- group 的两种写法 ----
case('15 字符串写法三级', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': 'a/b/c'}]})],
     {'items': '1', 'nodes': '3'})
case('16 全角斜杠', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': 'a／b'}]})],
     {'items': '1', 'nodes': '2'})
case('17 空段跳过', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1',
                                  'group': ['', '  ', 'a', '']}]})],
     {'items': '1', 'nodes': '1'})
case('18 长字符串写法（192 字节回归）',
     [('a.json', {S: [{'name': 'A', 'url': 'http://x/1',
                       'group': '澳大利亚／交通Radio 1BBC／日本 BBC Jazz／Lo-Fi Chillout／Groove Salad'}]})],
     {'items': '1', 'nodes': '5'}, ['Groove Salad'])

# ---- 排序 / 混排 ----
case('19 组内既有台又有子组',
     [('a.json', {S: [
         {'name': '首台', 'url': 'http://x/1', 'group': ['G']},
         {'name': '子台', 'url': 'http://x/2', 'group': ['G', 'H']},
         {'name': '根台尾', 'url': 'http://x/3'}]})],
     {'items': '3', 'nodes': '2'})
case('20 同名组大小写合并',
     [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': ['Rock']},
                      {'name': 'B', 'url': 'http://x/2', 'group': ['rock']}]})],
     {'items': '2', 'nodes': '1'})
case('21 多文件按名序', [('01-a.json', {S: [{'name': '前', 'url': 'http://x/1'}]}),
                        ('02-b.json', {S: [{'name': '后', 'url': 'http://x/2'}]})],
     {'files': '2', 'items': '2'})
case('22 大写后缀也认', [('A.JSON', {S: [{'name': 'A', 'url': 'http://x/1'}]})],
     {'files': '1', 'items': '1'})
case('23 非 json 忽略', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1'}]}),
                        ('b.txt', 'hello')], {'files': '1', 'items': '1'})
case('24 items 别名', [('a.json', {'items': [{'name': 'A', 'url': 'http://x/1'}]})],
     {'items': '1'})

# ---- 脏输入 ----
case('25 坏 JSON 不崩', [('bad.json', '{ "stations": [ {')], {'items': '0'})
case('26 混入非对象条目', [('a.json', {S: [1, 'x', None, {'name': 'A', 'url': 'http://x/1'}]})],
     {'items': '1'})
case('27 顶层是数组', [('a.json', [{'name': 'A', 'url': 'http://x/1'}])], {'items': '0'})
case('28 空文件', [('a.json', '')], {'items': '0'})
case('29 组名只有全角空格', [('a.json', {S: [{'name': 'A', 'url': 'http://x/1',
                                        'group': ['\u3000']}]})],
     {'items': '1', 'nodes': '0'})
case('30 组名是数字（非字符串段忽略，台落根层）',
     [('a.json', {S: [{'name': 'A', 'url': 'http://x/1', 'group': [123]}]})],
     {'items': '1', 'nodes': '0'})

# ---- 规模边界 ----
case('31 一层 4096 组（上限）',
     [('a.json', {S: [{'name': 'A%d' % i, 'url': 'http://x/%d' % i, 'group': ['g%d' % i]}
                      for i in range(4096)]})],
     {'items': '4096', 'nodes': '4096'})
case('32 一层 4200 组（超限不崩）',
     [('a.json', {S: [{'name': 'A%d' % i, 'url': 'http://x/%d' % i, 'group': ['g%d' % i]}
                      for i in range(4200)]})],
     {'items': '4200'})


def main():
    if not os.path.exists(HOST):
        print('缺 %s，先跑 python tools/make-uc-host.py --asan' % HOST)
        return 2
    bad = []
    for name, files, expect, must in CASES:
        stat, out, err, rc = run(files)
        problems = []
        if rc != 0 and 'ERROR: AddressSanitizer' in err:
            problems.append('ASan 报错')
        if 'runtime error' in err:
            problems.append('UBSan 报错')
        for k, v in expect.items():
            if k == 'nodes':            # 我按「组数」写，这里对到 groups 字段
                k = 'groups'
            got = stat.get(k, '<缺>')
            if got != v:
                problems.append('%s 期望 %s 实得 %s' % (k, v, got))
        for frag in must:
            if frag not in out:
                problems.append('dump 里没有「%s」' % frag)
        if problems:
            bad.append((name, problems, out[:600], err[:1200]))
            print('✗ %s  %s' % (name, '; '.join(problems)))
        else:
            print('✓ %s' % name)

    print('\n%d 个场景，失败 %d 个' % (len(CASES), len(bad)))
    for name, problems, out, err in bad[:3]:
        print('\n--- %s ---' % name)
        for p in problems:
            print('  ' + p)
        if out:
            print('  [stdout]\n' + '\n'.join('    ' + l for l in out.splitlines()[:12]))
        if err:
            print('  [stderr]\n' + '\n'.join('    ' + l for l in err.splitlines()[:16]))
    return 0 if not bad else 1


if __name__ == '__main__':
    sys.exit(main())
