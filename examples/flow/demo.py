"""用 C++ 的实际调用记录生成演示。封装编号只用于说明接口怎样串联。"""
import argparse
import json
import subprocess
import webbrowser
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import urlparse, parse_qs

HERE = Path(__file__).resolve().parent
MODES = ('normal', 'retry', 'missing')


def run(binary, mode, width, start=3, count=7):
    if mode not in MODES or width not in (2, 4) or not (0 <= start <= 64 and 1 <= count <= 64):
        raise ValueError('参数超出范围')
    proc = subprocess.run([str(binary), mode, str(width), str(start), str(count)],
                          capture_output=True, text=True, check=True, timeout=15)
    blocks = {}
    for line in proc.stdout.splitlines():
        kind, *args = line.split('\t')
        if kind == 'begin':
            block = blocks[args[0]] = {}
        else:
            block.setdefault(kind, []).append(args)
    steps, parts, contents = [], {}, {}
    confirmed = 0
    offline = False
    held = False
    session, file_id, handle = 9, 'file-1', 'H1'
    child = 100

    def add(label, title, code, route, detail, request_id, req, res, rows, headers, origin, **other):
        op = {'create':'create','first':'append','failed':'append','second':'append',
              'pending':'query','confirmed':'query','duplicate':'append','search':'search',
              'read':'read','loss':'read','inspect':'inspect_ranges'}[key]
        req = dict(api_version=1, interface_id=code.split()[0], operation=op,
                   session_id=session, request_id=request_id, **req)
        res = dict(request_id=request_id, status='complete', error=0) | res
        steps.append(dict(step=key, label=label, title=title, code=code, route=route,
                          detail=detail, request=req, response=res, rows=rows, headers=headers,
                          origin=origin, confirmed=confirmed, held=held, offline=offline,
                          disks=contents.copy(), **other))

    def ranges(records, offset):
        out = []
        cursor = offset
        for disk, pos, n, data in records:
            n, pos = int(n), int(pos)
            assert len(data) == n and disk == 'ABCD'[cursor // 4 % width]
            assert pos == cursor // (width*4)*4 + cursor % 4
            out.append([disk, cursor, pos, cursor-offset, n, data])
            cursor += n
        return out

    headers = ['分支', '文件起点', '盘内起点', '缓冲区起点', '字节数', '内容']
    for key, b in blocks.items():
        if key == 'create':
            name, version, size = b['handle'][0]
            version, confirmed = int(version), int(size)
            for disk, leaf, uuid, gen in b['create']:
                parts[disk] = dict(media_id=disk, fs_uuid=uuid, generation=int(gen), part_name=leaf)
                contents[disk] = ''
            assert len(parts) == width and len(b['probe']) == width
            layout = dict(layout_mode='stripe', disk_count=width, stripe_unit_bytes=4)
            target = dict(handle=handle, layout_version=version)
            ref = dict(file_id=file_id, layout_version=version)
            add('创建文件', '创建一份采集文件', 'F02 · E01 · E02', '从节点 → 主节点 → 单盘服务',
                f'应用只创建一个 stream。主节点选出 {width} 个可写分支，每个分支建一个子文件。每写满 4 字节就轮到下一个分支。此时文件里还没有数据。',
                40, dict(path=name, **layout), dict(file_id=file_id, **target, **layout),
                [[d, p['fs_uuid'], p['generation'], p['part_name'], '已创建'] for d,p in parts.items()],
                ['分支','文件系统标识','接入编号','子文件名','结果'], 'Files::create → PosixBranch::create',
                internal=dict(parts=list(parts.values())))
        elif key in ('first', 'failed', 'second'):
            first, fail = key == 'first', key == 'failed'
            base, rid, buf = (0,41,7) if first else (20,42,8)
            rows = ranges([(d,p,len(t),t) for d,p,t in b['write']],base)
            jobs = []
            for disk, at, local, mem, n, text in rows:
                child += 1
                old = contents[disk]
                assert local <= len(old)
                contents[disk] = old[:local]+text+old[local+n:]
                jobs.append(dict(parent_request_id=rid,child_id=child,part=parts[disk],
                                 file_offset_bytes=at,part_offset_bytes=local,byte_count=n,
                                 buffer_id=buf,buffer_offset_bytes=mem))
            payload = ''.join(row[-1] for row in rows)
            confirmed, busy = map(int,b['state'][0])
            held = bool(busy)
            req = dict(**target,file_offset_bytes=base,byte_count=len(payload),
                       buffer_id=buf,buffer_offset_bytes=0,ack_mode='durable')
            status = dict(confirmed_bytes=confirmed)
            if fail:
                status.update(status='reconcile',stage='sync_failed',error=5,error_name='EIO')
                label,title,detail = ('同步报错','B 同步报错，仍只确认 20 字节',
                    '两次子文件写入均已返回。演示程序让 B 的单盘同步返回 EIO，主节点随即停止本轮确认。从节点保留 uvwxyz，下一步查请求 42。')
            else:
                assert list(map(int, b['receipt'][0])) == [rid,confirmed]
                status.update(stage='synced',actual_bytes=len(payload),repeated=False)
                if first:
                    label,title,detail = ('写入首批','把前 20 字节分成五组',
                        'A 到 T 各占 1 字节。下面每行对应一次单盘写入。盘序轮完后从 A 继续写，A 上已有的内容保留。涉及的分支都同步成功，整份文件确认到 20 字节。')
                else:
                    retry = mode=='retry'
                    label,title = ('原号重试','用请求 42 重写原位置') if retry else ('追加内容','从第 21 个字节继续写')
                    detail = ('故障注入已解除。原请求号、起点和内容全部沿用，覆盖上次尝试写入的范围。' if retry else '文件已有 20 字节，新数据从文件偏移 20 开始，从缓冲区偏移 0 取。') + '本次写入 6 字节，文件累计确认 26 字节。'
            add(label,title,'F03 · E03 · E04','从节点 → 聚合层 → 单盘服务',detail,rid,req,status,
                rows,headers,'Recorder::flush → Files::append → split → write_at → sync',
                data=payload,sync=b['sync'],internal=dict(write_at=jobs,sync_results=[dict(media_id=d,result=r) for d,r in b['sync']]))
        elif key in ('pending','confirmed'):
            rid, at, n, ok, confirmed = map(int,b['query'][0])
            res = dict(target_request_id=rid,confirmed_bytes=confirmed,
                       stage='synced' if ok else 'pending',write_committed=bool(ok))
            if ok:
                res['actual_bytes']=n
            else:
                code,stage,media=b['failure'][0]
                res.update(last_error=int(code),failure_stage=stage,failed_media_id=media)
            rows=[['原请求',rid,'要查的写入编号'],['提交范围',f'[{at}, {at+n})','从偏移 20 起，连续 6 字节'],
                  ['累计确认',confirmed,'从文件开头算起']]
            if not ok:
                rows.append(['原写入报错',f'{media}.{stage}',f'错误号 {code}，保留原批次'])
                rows.append(['从偏移 20 试读',int(b['tail'][0][0]),'本次取回的字节数'])
            add('核对结果' if ok else '查询原号','请求 42 已确认' if ok else '新内容能读到吗？',
                'F05' if ok else 'F05 · F04','从节点 → 主节点',
                '查询本身有独立编号。target_request_id 指向写请求 42。' + ('本次确认了 6 字节，从文件开头共确认了 26 字节。' if ok else '查询成功，原写入仍在等待处理。此时从偏移 20 试读 6 字节，实际返回 0 字节。'),
                44 if ok else 43,dict(**target,target_request_id=rid),res,rows,
                ['查询项','值','含义'],'Files::query_write' if ok else 'Files::query_write → Files::read')
        elif key=='duplicate':
            rid, end, repeated = map(int,b['duplicate'][0])
            assert not b.get('write') and repeated
            add('重复提交','相同请求只写一次','F03','从节点 → 主节点',
                '再发一次已经成功的请求 42。主节点核对原起点和内容，直接返回原回执。没有再次调用单盘写入，文件仍为 26 字节。',
                rid,req,dict(stage='synced',confirmed_bytes=end,repeated=True,actual_bytes=6),
                [['原请求的业务量',6],['本轮新增字节',0],['累计确认字节',end]],['检查项','字节数'],'Files::append → Receipt::repeated')
        elif key=='search':
            session=12
            hit,v,n=b['hit'][0]
            add('检索文件','用文件名找到同一份记录','R02 · F01','客户端 → 服务端 → 主节点',
                '客户端在自己的会话中查找名称含 tre 的文件。服务端只返回有权查看的匹配项。随后凭文件标识和布局版本取数据，读取时再次检查访问权限。',
                50,dict(name_contains='tre'),dict(matches=[dict(**ref,path=hit,confirmed_bytes=int(n))]),
                [[hit,file_id,v,n]],['名称','文件标识','布局版本','已确认字节'],'FileService::search → Files::list → Files::stat')
        elif key in ('read','loss'):
            offline=key=='loss'
            at,n=(3,7) if offline else (start,count)
            rows=ranges(b.get('read',[]),at)
            if offline:
                disk,pos,sz=b['offline'][0]
                rows.append([disk,4,int(pos),1,int(sz),'离线'])
                title,detail='B 离线，整次跨盘读报错','再次读取偏移 3 起的 7 字节。A 返回了 D，下一组在 B，读取遇到 ENODEV。客户端收到错误。地面检查可以继续逐组查找仍可读取的内容。'
                res=dict(status='failed',error=19,error_name=b['error'][0][0])
            else:
                _,_,actual,data=b['result'][0]
                title='客户端读回 '+(data or '0 字节')
                detail=(f'跳过 {at} 字节，申请读取 {n} 字节。' +
                       ('按原文件顺序拼接 '+'、'.join(row[-1] for row in rows)+'。' if data else '起点已到达或超过文件末尾。')+
                       f'实际返回 {actual} 字节。')
                res=dict(actual_bytes=int(actual),end_of_file=at+int(actual)>=confirmed)
            add('分支离线' if offline else '跨盘回读',title,'R01 · F04 · E03','客户端 → 服务端 → 聚合层 → 单盘服务',
                detail,52 if offline else 51,dict(**ref,file_offset_bytes=at,byte_count=n),res,rows,headers,
                'FileService::fetch → Files::read → split → read_at',data='' if offline else data)
        elif key=='inspect':
            session=15
            size,good,lost=map(int,b['total'][0])
            rows=[]; good_ranges=[]; gaps=[]
            for start_s,sz,disk,error,data in b['range']:
                span=dict(file_offset_bytes=int(start_s),byte_count=int(sz),media_id=disk)
                if error=='ok': good_ranges.append(span)
                else: gaps.append(dict(**span,reason=error))
                rows.append([disk, start_s, sz, data or '缺失', '可读' if data else error])
            title=f'可读 {good} 字节，缺失 {lost} 字节' if lost else f'按原顺序取回全部 {good} 字节'
            detail=('缺口从文件偏移 '+'、'.join(str(x['file_offset_bytes']) for x in gaps)+' 开始。保留每一段的原位置，后面的内容仍能单独取回。' if lost else
                    '逐组读取并与输入内容逐字节比对。首批 20 字节和追加的 6 字节顺序一致，分组边界不会写进原文件。')
            add('地面核对',title,'G01 · F04','地面工具 → 只读文件视图',detail,60,dict(**ref,disk_set_id='set-1',task_id='task-1'),
                dict(confirmed_bytes=size,readable_ranges=good_ranges,missing_ranges=gaps,readable_bytes=good,missing_bytes=lost),
                rows,['分支','文件起点','字节数','内容','结果'],'inspect_ranges → Files::read',data=''.join(r[-1] for r in b['range']) if not lost else '')
    return dict(mode=mode,width=width,start=start,count=count,steps=steps)


def render(samples,live):
    template=(HERE/'view.html').read_text()
    return template.replace('/*DATA*/null',json.dumps(samples,ensure_ascii=False,separators=(',',':')).replace('<','\\u003c')).replace('/*LIVE*/false',json.dumps(live))


def serve(binary,page):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            addr,port=self.server.server_address
            if self.headers.get('Host')!=f'{addr}:{port}':
                self.send_error(403); return
            url=urlparse(self.path)
            mime='text/html'
            if url.path=='/': data=page
            elif url.path=='/sample':
                try:
                    q=parse_qs(url.query,strict_parsing=True,max_num_fields=4)
                    data=json.dumps(run(binary,q['mode'][0],int(q['width'][0]),int(q['start'][0]),int(q['count'][0])))
                    mime='application/json'
                except (KeyError,ValueError):
                    self.send_error(400); return
                except (OSError,subprocess.SubprocessError,AssertionError):
                    self.send_error(500); return
            else:
                self.send_error(404); return
            body=data.encode()
            self.send_response(200)
            self.send_header('Content-Type',mime+'; charset=utf-8')
            self.send_header('Cache-Control','no-store')
            self.send_header('Content-Length',str(len(body)))
            self.end_headers()
            self.wfile.write(body)
    with HTTPServer(('127.0.0.1',0),Handler) as server:
        url='http://127.0.0.1:%d/'%server.server_port
        print(url, '  按 Ctrl+C 结束',flush=True)
        webbrowser.open(url)
        try: server.serve_forever()
        except KeyboardInterrupt: pass


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--binary',type=Path,default=Path('build/flow'))
    parser.add_argument('--live',action='store_true')
    parser.add_argument('--check',action='store_true')
    opts=parser.parse_args()
    binary=opts.binary.resolve()
    samples=[run(binary,m,w,s,n) for m in MODES for w in (4,2) for s,n in ((3,7),(18,8),(24,8))]
    if opts.check:
        for sample in samples:
            steps=sample['steps']
            loss=sample['mode']=='missing'
            assert steps[-1]['response']['missing_bytes']==({4:8,2:12}[sample['width']] if loss else 0)
            assert steps[-1]['confirmed']==26
            if sample['mode']=='retry':
                q = steps[3]['response']
                assert (q['last_error'], q['failure_stage'], q['failed_media_id']) == (5, 'sync', 'B')
                assert [s['confirmed'] for s in steps[:7]]==[0,20,20,20,26,26,26]
        assert run(binary,'normal',4,26,8)['steps'][-2]['data']==''
        from catalog import validate
        validate(samples)
        print('PASS  18 组场景与文件末尾空读')
    elif opts.live:
        serve(binary,render(samples,True))
    else:
        out=binary.parent
        (out/'采集与回读演示.html').write_text(render(samples,False))
        (out/'调用记录.json').write_text(json.dumps([r for r in samples if r['width']==4 and r['start']==3],ensure_ascii=False,indent=2))
        print(out/'采集与回读演示.html')
