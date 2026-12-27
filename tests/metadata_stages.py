"""聚合层设计的六组小样本，执行 python3 tests/metadata_stages.py。
每轮只操作开发工作区 build 下新建的临时目录。四个目录共用本机文件系统。
用 A 至 D 模拟盘身份，真实调用文件和目录同步、扩展属性、改名与删除。
单写入者、一个固定布局。用独立进程的退出位置控制中断，用新进程读回。
这里只验证文档中的判断规则，不改变 C++ 原型或设备配置。
"""
import json, os, tempfile, zlib                                         # 读写清单，创建独立临时目录，校验记录。
from pathlib import Path                                                # 组织每个样本自己的路径。

DISKS = "ABCD"                                                        # 模拟四个按顺序轮转的分支。
LAYOUT = dict(file_id="file-1", layout_version=1, unit=4, members=DISKS)  # 只使用一套四分支布局。
ATTR = "user.agg.layout"                                             # 测试用的扩展属性名称。
FIRST = b"ABCDEFGHIJKLMNOPQRST"                                     # 原来已经提交的内容。
FULL = FIRST + b"uvwxyz"                                            # 第二批从位置 20 开始追加。
BUILD = Path(__file__).resolve().parents[1] / "build"                 # 只在本项目的构建目录运行。


def require(ok, message):                                              # 即使 Python 开启优化也保留检查。
    if not ok:                                                         # 一旦实际结果不符就停止。
        raise RuntimeError(message)                                    # 输出失败位置和原因。


def encode(item):                                                      # 同样的字段始终用同一顺序保存。
    return json.dumps(item, sort_keys=True, separators=(",", ":")).encode()


def pack(item):                                                        # 长度和校验值用于识别半条记录或字节损坏。
    raw = encode(item)                                                 # 先固定参与校验的字节。
    return encode([len(raw), zlib.crc32(raw), item])                   # 这里用 CRC32 检查意外损坏。


def unpack(raw):                                                       # 读回时重算长度和校验值。
    length, crc, item = json.loads(raw)                                # 解析一条记录。
    if len(encode(item)) != length or zlib.crc32(encode(item)) != crc:
        raise ValueError("record checksum")                            # 交给上层隔离错误副本。
    return item                                                        # 校验通过后再判断业务内容。


def sync_dir(folder):                                                  # 持久保存当前目录的文件名变化。
    fd = os.open(folder, os.O_DIRECTORY | os.O_RDONLY)                 # 打开目录本身。
    try:
        os.fsync(fd)                                                   # 等待目录同步。
    finally:
        os.close(fd)                                                   # 失败时也关闭目录。


def new_record(file, raw):                                             # 样本用独立文件模拟逐条追加的记录。
    with file.open("xb") as out:                                      # 只新建，不覆盖已有记录。
        out.write(raw)                                                 # 写入编码后的信息。
        out.flush()                                                    # 先从 Python 的缓冲交给系统。
        os.fsync(out.fileno())                                         # 再等待文件同步。
    sync_dir(file.parent)                                              # 确认新名称。


def all_records(root, name, body, members=DISKS):                       # 向指定的各分支写入同一决定。
    for disk in members:
        new_record(root / disk / name, pack(body))                     # 每份都单独同步。


def part(root, disk, name="stream"):                                  # 找到这个分支的子文件。
    return root / disk / f"{name}.p0{DISKS.index(disk)+1}of04"         # 与 C++ 示例的成员名保持一致。


def create(root, members=DISKS):                                       # 仅创建本操作计划内的成员。
    for disk in members:
        p = part(root, disk)                                           # 目标必须是新名字。
        with p.open("xb") as f:
            os.setxattr(f.fileno(), ATTR, pack(dict(LAYOUT, disk=disk))) # 写入归属、布局和当前成员。
            os.fsync(f.fileno())                                       # 保存扩展属性。
        sync_dir(p.parent)                                             # 保存子文件名。


def valid_member(p, disk):                                             # 同名也要核对归属。
    try:
        return unpack(os.getxattr(p, ATTR)) == dict(LAYOUT, disk=disk)   # 严格匹配当前测试布局。
    except (ValueError, OSError):
        return False                                                   # 读失败或内容不符，停止改动。


def pieces(offset, count):                                             # 按原文件位置返回每一段的分支和盘内位置。
    while count:
        group, inside = divmod(offset, LAYOUT["unit"])                 # 按每组四字节计算组号和组内位置。
        cycle, index = divmod(group, len(DISKS))                        # 除以分支数得到轮次和盘序。
        size = min(count, LAYOUT["unit"] - inside)                     # 这一段不越过当前组的结尾。
        yield DISKS[index], cycle * LAYOUT["unit"] + inside, offset, size
        offset += size                                                 # 下一段在原文件中的起点。
        count -= size                                                  # 剩余待处理的字节数。


def write_range(root, start, stop):                                    # 按原位置写入指定区间。
    for disk, local, pos, length in pieces(start, stop - start):
        with part(root, disk).open("r+b", buffering=0) as f:
            n = os.pwrite(f.fileno(), FULL[pos:pos+length], local)      # 使用子文件偏移写入。
            require(n == length, "short write")                        # 样本遇到短写立即停止确认。
            os.fdatasync(f.fileno())                                   # 等待相关数据同步。


def read_back(root, size, name="stream"):                             # 按盘序重新拼回指定长度的内容。
    data = bytearray()                                                 # 避免按文件名直接首尾拼接。
    for disk, local, pos, n in pieces(0, size):
        p = part(root, disk, name)                                      # 逐个成员检查身份和布局。
        require(valid_member(p, disk), "member or layout mismatch")
        with p.open("rb") as f:
            data.extend(os.pread(f.fileno(), n, local))                 # 向结果中追加本盘的正确范围。
        require(len(data) == pos+n, "short read")                      # 拒绝用空白替代缺口。
    return bytes(data)


def decision(seq, length):                                             # 只为本例中的请求 41、42 生成提交决定。
    return dict(LAYOUT, session=9, request=seq, previous=seq-1, confirmed=length, state="commit")


def seed(root):                                                        # 构造四个成员和共同的旧提交点。
    create(root)
    write_range(root, 0, 20)
    all_records(root, "c41", decision(41, 20))


def inspect(root):                                                     # 读取固定样本的两代记录，分类而不改盘。
    for disk in DISKS:
        require(unpack((root/disk/"c41").read_bytes()) == decision(41, 20), "base record")
    require(read_back(root, 20) == FIRST, "old data")                  # 核对旧提交和现有内容。
    good = []                                                          # 收集能通过结构校验的新记录。
    for disk in DISKS:
        try:
            good.append(unpack((root/disk/"c42").read_bytes()))
        except (FileNotFoundError, ValueError):
            continue                                                   # 未写或损坏不作为确认依据。
    if not good:
        return "hold20"                                               # 没有可核实的新记录，先保留旧范围。
    if any(item != good[0] for item in good) or good[0] != decision(42, 26):
        return "conflict"                                             # 同序号冲突或字段异常时禁止按票数猜测。
    require(read_back(root, 26) == FULL, "new data")                   # 本例用已知内容独立比对新范围。
    return "complete26" if len(good)==4 else "repair"                 # 副本缺失或坏掉时先核对。


def run_child(action, exit_code):                                      # 工作进程和读取进程互不共享后续内存状态。
    pid = os.fork()                                                    # 只有子进程执行传入的操作。
    if pid == 0:
        try:
            action()
        except BaseException as exc:
            os.write(2, (repr(exc)+"\n").encode())                      # 显示意外异常，不能误当作预期中断。
            os._exit(1)
        os._exit(exit_code)                                            # 在指定边界立即退出，不做 Python 清理。
    _, status = os.waitpid(pid, 0)                                     # 父进程等待该次操作结束。
    require(os.waitstatus_to_exitcode(status)==exit_code, "worker exit")


def fixture(action):                                                  # 每个场景从全新的目录开始。
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="agg-") as folder:
        root = Path(folder)
        for disk in DISKS:
            (root/disk).mkdir()                                        # 在同一块文件系统里创建 A、B、C、D。
        sync_dir(root)
        action(root)                                                   # 只传入刚创建的私有目录。


def stage1(root):                                                     # 读回四个成员的真实扩展属性。
    seed(root)
    require(read_back(root, 20) == FIRST, "layout")
    print("01  xattr=4/4  read=ABCDEFGHIJKLMNOPQRST", flush=True)


def stage2(root):                                                     # 有四份记录时，区分损坏和内容冲突。
    seed(root)
    write_range(root, 20, 26)
    all_records(root, "c42", decision(42, 26), "ABC")
    damaged = bytearray(pack(decision(42, 26)))                        # 故意改变确认长度，保留原校验值。
    damaged[damaged.index(b'26')] = ord("1")
    new_record(root/"D"/"c42", damaged)
    require(inspect(root) == "repair", "bad copy")
    (root/"D"/"c42").unlink()                                         # 唯一测试目录中换成另一种异常。
    new_record(root/"D"/"c42", pack(decision(42, 25)))                 # 这次错误内容带着匹配的校验值。
    require(inspect(root) == "conflict", "conflicting records")
    print("02  bad_crc=repair  same_seq_26_26_26_25=conflict", flush=True)


def change(root, op, limit):                                          # 创建、改名和删除在独占样本目录中进行。
    intent = dict(LAYOUT, op=op, old="stream", new="video")             # 本轮操作的身份与名称。
    for d in DISKS:
        require(unpack((root/d/(op+".intent")).read_bytes())==intent, "intent")
    for disk in DISKS[:limit]:
        old, new = part(root,disk), part(root,disk,"video")
        if op=="create":
            if not old.exists():
                create(root,disk)                                       # 只补未创建的成员。
            require(valid_member(old,disk), "unexpected member")
        elif op=="rename":
            if old.exists():
                require(valid_member(old,disk) and not new.exists(), "name conflict")
                old.rename(new)                                         # 临时目录只有一个写入者，不处理并发覆盖。
                sync_dir(new.parent)
            require(valid_member(new,disk), "rename identity")          # 已改名的成员只核实身份。
        elif op=="delete" and new.exists():
            require(valid_member(new,disk), "delete identity")          # 只有目标身份匹配后才允许删除。
            new.unlink()
            sync_dir(new.parent)


def stage3(root):                                                      # 分别在两份成员操作后结束写入进程。
    for op in ("create","rename","delete"):
        all_records(root,op+".intent",dict(LAYOUT,op=op,old="stream",new="video"))
        run_child(lambda:change(root,op,2), 71)
        counts = tuple(sum(part(root,d,n).exists() for d in DISKS) for n in ("stream","video"))
        require(counts=={"create":(2,0),"rename":(2,2),"delete":(0,2)}[op], "interruption")
        run_child(lambda:change(root,op,4),0)                           # 新进程读意图，补做其余操作。
        change(root,op,4)                                               # 再执行一次，核对幂等性。
        all_records(root,op+".done",dict(LAYOUT,op=op))
        if op=="create":
            write_range(root,0,20)
            all_records(root,"c41",decision(41,20))
            write_range(root,20,26)
            all_records(root,"c42",decision(42,26))
            require(inspect(root)=="complete26", "append")
        elif op=="rename":
            require(read_back(root,26,"video")==FULL, "renamed bytes")
        else:
            require(not any(part(root,d,n).exists() for d in DISKS for n in ("stream","video")), "deleted")
        print(f"03  {op}  interrupted(stream,video)={counts}  replay_twice=ok",flush=True)


def stage4(root, subset):                                              # 在不同副本数下中断，重新启动读取进程。
    seed(root)
    def writer():
        write_range(root,20,26)
        all_records(root,"c42",decision(42,26),subset)
    run_child(writer,72)
    def reload():
        result=inspect(root)                                           # 仅依靠临时目录和这个样本的预期值核对。
        require(result==("hold20" if not subset else "complete26" if len(subset)==4 else "repair"),"recovery")
        if result=="repair":                                          # 只在身份、记录、全部数据一致且副本缺失时补齐。
            copies=[root/d/"c42" for d in DISKS]                        # 恢复端自行查找哪一份已存在。
            raw=next(p.read_bytes() for p in copies if p.exists())
            for p in copies:
                if not p.exists():
                    new_record(p,raw)                                   # 只补缺的分支，不覆盖已有记录。
            require(inspect(root)=="complete26","repaired")
        print(f"04  copies={subset or 'none'}  first={result}  final={20 if not subset else 26}",flush=True)
    run_child(reload,0)


def stage5(root):                                                      # 模拟 B 不参与读取，保留原文件坐标。
    seed(root)
    write_range(root,20,26)
    all_records(root,"c42",decision(42,26))
    missing, readable=[],0
    for disk,local,pos,n in pieces(0,26):
        if disk=="B":
            missing.append((pos,pos+n))                                # 记录原文件里的缺口，右端不含。
        else:
            data=part(root,disk).read_bytes()[local:local+n]
            require(data==FULL[pos:pos+n],"position")
            readable+=len(data)
    require(missing==[(4,8),(20,24)] and readable==18, "unavailable ranges")
    require(part(root,"C").read_bytes()[4:6]==b"yz","tail position")  # 最后一段仍在原位。
    print(f"05  B excluded  confirmed=26  readable={readable}  missing={missing}",flush=True)


def stage6(root):                                                      # 模拟单盘同步回执，核对每个必需字段。
    seed(root)
    expected={(42,"B",8,4,4),(42,"C",3,4,2)}                          # 请求号、盘、接入代次、子文件起点和数量。
    accepted=set()
    progression=[]
    for reply in [(42,"B",7,4,4),(42,"C",3,4,2),(42,"C",3,4,2),(42,"B",8,4,4)]:
        if reply in expected:
            accepted.add(reply)                                        # 迟到回执不计入，重复回执只算一次。
        progression.append(len(accepted))
    require(progression==[0,1,1,2],"generation or duplicate")
    def release(stopped, committed):                                   # 原缓冲区需保留至可安全复用。
        return accepted==expected and stopped and committed             # 设备停用与文件提交都要确认。
    results=[int(release(stop,done)) for stop in (0,1) for done in (0,1)]
    require(results==[0,0,0,1],"early buffer release")
    print("06  valid_sync_receipts=0,1,1,2  buffer_reuse=0,0,0,1",flush=True)


if __name__=="__main__":
    BUILD.mkdir(exist_ok=True)
    for step in [stage1,stage2,stage3]:
        fixture(step)                                                   # 顺序检查结构、副本和成组操作。
    for mask in range(16):                                             # 覆盖四个分支所有可能的副本组合。
        subset="".join(d for i,d in enumerate(DISKS) if mask & (1<<i))
        fixture(lambda root:stage4(root,subset))
    for step in [stage5,stage6]:
        fixture(step)                                                   # 最后核对掉盘和两层同步回执。
