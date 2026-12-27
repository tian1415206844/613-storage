"""根据运行记录生成逐步说明。需要 WeasyPrint。"""
from pathlib import Path
from html import escape
import json
from weasyprint import HTML
out=Path(__file__).resolve().parents[2]/'build'
normal,retry,loss=[{s['step']:s for s in sample['steps']} for sample in json.loads((out/'调用记录.json').read_text())]
pages=[]
def page(tag,title,lead):
    pages.append(f'<section><div class="top"><b>613　分布式文件系统</b><span>{tag}</span></div><h1>{title}</h1><p class="lead">{lead}</p>')
def add(s):pages[-1]+=s
def h(s):add(f'<h2>{s}</h2>')
def p(s):add(f'<p>{s}</p>')
def note(s):add(f'<aside>{s}</aside>')
def src(s):add(f'<footer>{s}</footer>')
def flow(*names):add('<div class="flow">'+'<em>→</em>'.join(f'<b>{x}</b>' for x in names)+'</div>')
def table(headers,rows,widths):
    def line(xs,cell):
        return '<tr>'+''.join(f'<{cell} style="width:{w}%">{escape(str(x))}</{cell}>' for x,w in zip(xs,widths))+'</tr>'
    add('<table>'+line(headers,'th')+''.join(line(r,'td') for r in rows)+'</table>')
def sample(k):s=normal[k];table(s['headers'],s['rows'],[12,18,18,22,14,16])
page('01　业务全程','接口字段设计与业务演示','从节点采集的数据怎样写入存储设备，客户端又怎样读回其中一段？用一份只有 26 字节的文件，逐步跟踪每次请求、每个子文件和最后读到的内容。')
h('先看文件如何写入')
flow('从节点<br>暂存采集数据','主节点<br>选盘、算位置','单盘服务<br>处理子文件','主节点<br>汇总并确认')
p('上图表示控制请求和处理顺序。目标系统中，主节点负责权限、布局和结果，采集数据通过 PCIe 点对点传输，直接在从节点缓冲区与 NVMe 存储设备之间移动。')
h('再看文件如何取回')
flow('客户端<br>搜索名称','服务端<br>返回匹配项','文件服务<br>按范围读','客户端<br>收到内容')
table(['环节','接口','交给下一步的内容'],[
['创建','F02、E01、E02','主节点返回文件标识、打开凭据和布局版本。'],
['追加','F03、E03、E04','把一批数据拆到各盘，确认结果关联原请求。'],
['查询','F05','给出原写请求是否完成、文件累计确认量。'],
['检索与回读','R02、R01、F04','用文件标识和版本发起读取，按原顺序拼接。'],
['地面核对','G01','列出可读片段和缺失片段在原文件中的位置。']],[21,29,50])
note('打开“采集与回读演示.html”，先选“正常记录”和“四分支”。每按一次右箭头前进一步。“请求与回执”列出传递的值，“字段怎么读”逐项解释。')
src('技术协议 §3.2.1、§3.2.2　·　技术方案表 2-76、3-8、3-13　·　演示入口 examples/flow/main.cpp')
page('02　创建文件　/　F02','哪些编号要带到下一步','把这份文件命名为 stream。应用看到一个文件。主节点创建四个子文件，记录它们分布在哪些盘上，以及按什么顺序读写。')
h('请求 40　创建一份条带文件')
table(['字段','值','为什么传这个值'],[
['session_id','9','代表这次连接。主节点按会话检查访问资格。'],
['request_id','40','标记这次创建。回执同样带 40。'],
['path','stream','应用查找文件时使用的名称。'],
['layout_mode','stripe','一组写完后换到下一个分支。'],
['disk_count','4','按 A、B、C、D 的顺序分盘。'],
['stripe_unit_bytes','4','每组最多 4 字节。示例把每个字节画成一个字母。']],[32,17,51])
h('创建成功后，主节点返回三个不同用途的值')
table(['字段','值','交给谁使用'],[
['file_id','file-1','跨会话识别文件。后面的检索和地面核对仍用它。'],
['handle','H1','从节点在会话 9 中使用的打开凭据。写入时带上它。'],
['layout_version','1','指明当前的分盘规则。带错版本会返回 ESTALE，调用方要重新取得布局。']],[32,17,51])
p('B 分支上的子文件名是 stream.p02of04，表示四个子文件中的第二个。聚合层先核对盘身份，再让单盘服务独占创建，避免覆盖同名内容。')
note('本机程序用文件名和版本构成 Handle。H1、file-1、会话号和缓冲区编号由演示层补入，便于跟踪跨模块关联。')
src('技术方案表 2-5、2-10、2-12　·　master/control/files.cpp 第 44–89 行　·　interfaces/storage.hpp')
page('03　首批写入　/　F03、E03','20 字节为什么写了五次','从节点把 ABCDEFGHIJKLMNOPQRST 放在缓冲区 7 中。缓冲区是一块暂存数据的内存。请求 41 从文件起点写 20 字节，聚合层将它拆成五次单盘写入。')
sample('first')
h('只看第二行的 EFGH')
table(['字段','值','从哪里开始数'],[
['file_offset_bytes','4','原文件里，EFGH 前面已有 ABCD。'],
['part_offset_bytes','0','B 第一次收到数据，从自己的子文件开头写。'],
['buffer_offset_bytes','4','从这批输入的开头跳过 ABCD，再取 EFGH。'],
['byte_count','4','本次单盘写入取四个字节。']],[35,12,53])
h('再看最后一行的 QRST')
p('前四组刚好轮完四个分支。第五组又轮到 A。A 已有 ABCD，所以 QRST 写到 A 的偏移 4。A 的子文件最终是 ABCDQRST。')
note('起点从 0 算。原文件偏移 16 除以每组 4 字节，得到组号 4。组号 4 除以 4 个分支，余数 0 选中 A，商 1 表示 A 已放过一整组，所以盘内起点是 1 × 4 = 4。')
src('技术方案 §2.3.2、表 3-8　·　master/aggregation/layout.cpp 第 7–25 行　·　演示“写入首批”')
page('04　继续记录　/　F03、E04','追加 6 字节，文件变成 26 字节','第二批只有 uvwxyz。请求号从 41 换到 42，打开凭据 H1 和布局版本 1 保持不变。文件偏移从 20 开始，新的缓冲区 8 从头取数据。')
sample('second')
h('聚合层交给单盘服务的内容')
p('文件前五组依次在 A、B、C、D、A。下一组轮到 B。B、C 各已有四个字节，所以两次盘内写入的起点都是 4。B 从新缓冲区取前四个字节，C 再取最后两个。')
table(['字段','B 分支','C 分支','含义'],[[k,*[job[k] for job in normal['second']['internal']['write_at']],desc] for k,desc in [
('parent_request_id','来自同一笔追加。'),('child_id','每项工作有独立编号。'),('file_offset_bytes','两段在文件中首尾相接。'),('part_offset_bytes','各自子文件内的位置。'),('buffer_offset_bytes','同一批输入的两个起点。'),('byte_count','4 加 2，刚好 6 字节。')]],[34,15,15,36])
h('三种字节数分开记')
p('byte_count 是申请量。actual_bytes 是原请求成功处理的业务量。confirmed_bytes 是从文件开头连续确认的总量。这次依次为 6、6、26。')
note('条带大小决定每组怎样跨盘，分片策略决定何时另建文件。预留的空间只用于接下来的写入。查询文件长度时看已经确认的内容。')
src('技术方案表 2-12、2-14、2-21　·　master/control/files.cpp 第 117–163 行　·　演示“追加内容”')
page('05　同步失败与重试　/　F05','查的是 42，为什么又出现 43','切到“同步失败与重试”。程序让 B 在第二批写入后的同步步骤返回 EIO。这个错误表示本轮同步未取得成功结果。文件长度仍是 20，从节点继续保留 6 字节。')
table(['步骤','请求号','查询目标','累计确认','处理结果'],[[retry[k]['label'],retry[k]['request']['request_id'],retry[k]['request'].get('target_request_id','—'),retry[k]['confirmed'],d] for k,d in [
('first','首批完成。'),('failed','B 同步报错，暂存内容仍在。'),('pending','查到了记录，原写入仍待处理。'),('second','沿用原号和原位置重写。'),('confirmed','原写请求已确认。'),('duplicate','复用原回执，新增 0 字节。')]],[19,13,16,16,36])
h('两次查询本身都成功了')
table(['回执字段','查询 43','查询 44'],[[f,str(retry['pending']['response'][f]).lower(),str(retry['confirmed']['response'][f]).lower()] for f in ['status','target_request_id','write_committed','confirmed_bytes']],[42,29,29])
p('status 回答查询有没有完成。write_committed 回答原写入有没有计入文件。第一次查询完成时，原写入仍待处理，所以从文件偏移 20 开始试读，取回 0 字节。')
note('本例解除一次性同步故障后，在相同位置重写同一批数据。若设备已实际离线，需先核对设备访问状态，再按新布局处理未确认部分。两种处置条件不同。')
src('方案表 2-12、2-13、3-4　·　master/control/files.cpp 第 179 行起　·　examples/flow/main.cpp 第 94–136 行')
page('06　客户端访问　/　R02、R01、F04','客户端怎样读到 DEFGHIJ','客户端在会话 12 搜索名称含 tre 的文件。服务端返回 stream、文件标识 file-1 和布局版本 1。客户端据此申请跳过 3 字节，再读 7 字节。')
flow('R02<br>查找 tre','R01<br>申请范围','F04<br>拆成三段','E03<br>分别读取')
sample('read')
h('读回的数据放在哪里')
p('A 只取第一组最后的 D，放在接收区开头。B 取 EFGH，紧接在 D 后。C 再取 IJ，放在接收区偏移 5。按 1、4、2 字节拼起来，正好得到 DEFGHIJ。')
h('换几个起点，观察实际返回量')
table(['跳过字节','申请量','实际返回','收到的内容','原因'],[
[3,7,7,'DEFGHIJ','跨三个条带单元。'],[18,8,8,'STuvwxyz','跨过两次写入的交界。'],[24,8,2,'yz','文件末尾只余 2 字节。'],[23,18,3,'xyz','本机运行版自定义范围。']],[17,13,18,21,31])
note('当文件共确认 26 字节，读取从偏移 23 开始，最多还能读 26 − 23 = 3 字节。申请量再大，返回量也只有 3。读取范围内遇到离线分支时按错误处理。')
src('方案表 3-13、4-9、5-2　·　server/file_service.hpp 第 12–24 行　·　Files::read 第 165–177 行')
page('07　分支离线　/　G01','文件长 26 字节，为什么只能读出 18','切到“分支离线”。写入全部确认后，程序把分支 B 的状态改为离线。再次请求 DEFGHIJ 时，普通读取在 B 上遇到 ENODEV。地面工具按组检查，继续读取后面的健康分支。')
s=loss['inspect'];table(s['headers'],s['rows'],[15,20,17,23,25])
h('先定位缺口，再计算可读量')
p('第一处缺口是 [4,8)，原内容是 EFGH。第二处是 [20,24)，原内容是 uvwx。两处共缺 8 字节，因此可读 26 − 8 = 18 字节。偏移 24 的 yz 仍在原位置。')
table(['相同输入，更换布局','B 负责的区间','可读字节','缺失字节'],[
['四分支','[4,8)、[20,24)',18,8],['两分支','[4,8)、[12,16)、[20,24)',14,12]],[30,38,16,16])
note('confirmed_bytes 记录之前连续确认到哪里。readable_bytes 统计这次还能读到多少。missing_ranges 保留缺口原位置。直接把健康片段拼紧，会把后面的数据移到错误位置。')
src('方案表 2-12、2-72　·　ground-tools/export.hpp 第 18–34 行　·　演示“地面核对”')
page('08　协作边界　/　E、P','谁能确认一批数据已经写完','主节点管整份文件，单盘服务管自己的子文件，平台负责设备是否还在访问内存。三方分别报告实际完成的工作。')
table(['交接','关键字段','接收方怎样使用'],[
['聚合层 → 单盘服务\nE03','part、part_offset_bytes、byte_count','核对介质、文件系统、接入编号和子文件名，按本盘位置处理。'],
['单盘服务 → 聚合层\nE04','media_id、generation、ranges、error','各盘只确认自己的范围。聚合层核对原请求，再推进整份文件的连续确认位置。'],
['主从节点 → 平台\nP01','child_id、buffer_id、buffer_offset_bytes','把一次传输与已登记内存、设备和位置绑定。'],
['平台 → 主从节点\nP02','transferred_bytes、device_stopped、visible','核对设备传输量和停止状态。接收方读数据前还要检查可见性。']],[27,32,41])
h('从节点什么时候能覆盖旧缓冲区')
p('以请求 42 为例，文件偏移 20 加 6 等于 26。约定的同步成功、连续确认长度达到 26，并且相关设备都已停止访问这段内存，才可以把这块缓冲区交给下一批数据。')
h('从运行代码查到字段')
p('在《接口字段对照表》的“逐字段查询”筛选 E03，查 part_offset_bytes。旧成员 Slice.physical 表示子文件内偏移。接着看 master/aggregation/layout.cpp 的 split 和 ext4-reliability/posix_branch.cpp 的 write_at。')
note('演示中用普通文件执行读写，临时目录模拟分支。C++ 进程内调用替代远程服务。P01、P02 属于平台对接设计，设备状态由目标平台提供。')
src('技术方案表 2-21、3-4、3-6、3-8　·　interfaces/extensions.hpp　·　platform/transport.hpp')
page('09　使用索引','按业务问题找到接口和代码','《接口字段对照表》保留 24 组编号。先看操作索引，再按组号、动作和方向查参数。带星号的字段是对应动作的必填项。公共请求头与回执头单列。')
table(['要查的内容','接口组','代码或设计目录'],[
['目录、创建、追加、回读、查询','F01–F05','master/control、node-sdk'],
['文件变更、空间、记录策略、通信','F06–F09','master、node-sdk'],
['盘身份、子文件、读写与同步','E01–E04','ext4-reliability、interfaces'],
['接回、空间预留、布局与保护','E05–E07','ext4-reliability、master'],
['设备传输、查询与停止','P01–P02','platform、interfaces'],
['远程文件、检索、预览、任务和扩展','R01–R05','server、client、interfaces'],
['地面核对和导出','G01','ground-tools']],[40,20,40])
h('在 Linux 上重新生成运行记录')
p('在开发工作区执行 make flow-live。每次点击“重新运行”，程序都创建一套临时子文件，完成写入、读取和核对后清理。浏览器按步骤查看这一轮记录。按 Ctrl+C 停止服务。')
p('执行 make flow 生成独立网页和调用记录。执行 make flow-check 核对三种场景、两种布局与三种读取方式。样本使用 4 字节分组，便于逐字母对照。')
h('设计依据')
p('各接口组对应的方案条目见 interfaces/接口草案.json 的 basis 字段。技术协议规定业务能力，方案说明处理流程。接口编号和字段名由项目定义。')
src('接口正文 interfaces/接口字段设计.md　·　演示说明 examples/flow/README.md')
css='''@page{size:A4;margin:16mm 17mm 18mm;@bottom-left{content:"分布式文件系统　/　接口字段设计与业务演示";font:9pt "Noto Sans CJK SC";color:#555}@bottom-right{content:counter(page)"　/　9";font:10pt "Noto Sans CJK SC"}}
body{font:11.4pt/1.68 "Noto Sans CJK SC";color:#161818;margin:0}section{break-before:page}section:first-child{break-before:auto}.top{font-size:10pt;border-bottom:1.8pt solid black;padding-bottom:7pt;display:flex;justify-content:space-between}h1{font-size:21pt;margin:14pt 0 6pt;line-height:1.35}h2{font-size:13.5pt;margin:14pt 0 6pt}p{margin:6pt 0 9pt}.lead{font-size:12pt;line-height:1.7}table{width:100%;border-collapse:collapse;font-size:10.5pt;table-layout:fixed;line-height:1.55;margin:10pt 0 13pt}th,td{box-sizing:border-box;padding:5pt 5pt;border-bottom:.6pt solid #bbb;overflow-wrap:anywhere;text-align:left;white-space:pre-line}th{background:#ededeb;border-top:1pt solid #111;border-bottom:1pt solid #111}aside{border-left:2pt solid black;background:#f3f3f1;padding:9pt 12pt;margin:14pt 0;font-size:11pt}footer{font-size:9pt;border-top:.7pt solid #888;padding-top:7pt;margin-top:16pt;color:#505455}.flow{display:flex;justify-content:space-between;align-items:center;margin:10pt 0 13pt}.flow b{text-align:center;display:block;font-size:10.5pt;font-weight:500;line-height:1.5;width:20%;border:1pt solid #111;padding:5pt 0}.flow em{font-size:16pt;font-style:normal}'''
html='<meta charset="utf-8"><title>接口字段设计与业务演示</title><style>'+css+'</style>'+''.join(x+'</section>' for x in pages)
doc=HTML(string=html).render()
print(len(doc.pages),[(i+1,round(max([x.position_y+x.height for x in p._page_box.descendants() if type(x).__name__=='TextBox' and x.position_y<1065]))) for i,p in enumerate(doc.pages)])
for p in doc.pages:
    for box in p._page_box.descendants():
        if type(box).__name__ in ("TableBox","TextBox") and box.position_x+box.width>733:
            print("overflow",box.position_x+box.width,getattr(box,"text","table"))
assert len(doc.pages)==9
doc.write_pdf(out/'接口字段设计与业务演示.pdf')
