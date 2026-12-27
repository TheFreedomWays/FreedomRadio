"""编一个本机版 uc_host（不走真机就能验电台表的层级 / 排序 / 容错）。

只链 data/usercat.c + data/json.c，platform/paths.h 只用声明（日志桩在 uc-host.c 里补）。
产物固定写到 build/out/uc_host.exe，正好是 tools/fuzz-usercat.py 默认找的位置。

用法（在 freedom-radio-app/ 下）：
    python tools/make-uc-host.py            # 普通版，跑对拍 → build/out/uc_host.exe
    python tools/make-uc-host.py --asan     # ASan+UBSan 版，跑边界 → build/out/uc_host_asan.exe
    python tools/fuzz-usercat.py 400
    python tools/edge-usercat.py
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
SRC = os.path.join(APP, 'src')
OUT = os.path.join(APP, 'build', 'out')


def main():
    asan = '--asan' in sys.argv
    os.makedirs(OUT, exist_ok=True)
    exe = os.path.join(OUT, 'uc_host_asan.exe' if asan else 'uc_host.exe')
    cmd = [sys.executable, '-m', 'ziglang', 'cc', '-std=c11']
    cmd += (['-g', '-O1', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
            if asan else ['-O2'])
    cmd += ['-I', SRC, '-o', exe,
            os.path.join(HERE, 'uc-host.c'),
            os.path.join(SRC, 'data', 'usercat.c'),
            os.path.join(SRC, 'data', 'json.c')]
    print('build:', 'asan' if asan else 'release')
    rc = subprocess.call(cmd)
    if rc != 0:
        print('build failed rc=%d（先 pip install ziglang）' % rc)
        return rc
    print('ok ->', exe)
    return 0


if __name__ == '__main__':
    sys.exit(main())
