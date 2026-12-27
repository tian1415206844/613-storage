"""普通文件的部分写入。只调整本进程的单文件大小上限，退出时清理临时文件。"""
import errno
import os
import resource
import signal
import tempfile
from pathlib import Path

def run():
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        path = Path(tmp) / 'clip'
        with path.open('x+b', buffering=0) as stream:
            fd = stream.fileno()
            first = os.write(fd, b'ABCDEFGHIJKLMNOPQRST')
            limit = resource.getrlimit(resource.RLIMIT_FSIZE)
            old = signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            try:
                resource.setrlimit(resource.RLIMIT_FSIZE, (24, limit[1]))
                accepted = os.write(fd, b'uvwxyz')
                mid = os.pread(fd, 26, 0)
                try:
                    os.write(fd, b'yz')
                except OSError as exc:
                    if exc.errno != errno.EFBIG:
                        raise
                else:
                    raise RuntimeError('expected EFBIG')
            finally:
                resource.setrlimit(resource.RLIMIT_FSIZE, limit)
                signal.signal(signal.SIGXFSZ, old)
            # 前四个字节已写入，解除限制后只补写余下的两个。
            rest = os.write(fd, b'uvwxyz'[accepted:])
            os.fdatasync(fd)
            result = os.pread(fd, 27, 0)
            if (first, accepted, mid, rest, result) != (
                20, 4, b'ABCDEFGHIJKLMNOPQRSTuvwx', 2, b'ABCDEFGHIJKLMNOPQRSTuvwxyz'
            ):
                raise RuntimeError('short write mismatch')
            print(f'SHORT PASS first={first} accepted={accepted} size={len(mid)} '
                  f'next=EFBIG rest={rest} final={len(result)}')

if __name__ == '__main__':
    Path('build').mkdir(exist_ok=True)
    run()
