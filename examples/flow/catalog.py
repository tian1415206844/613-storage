"""从字段设计正文生成可筛选工作簿和 JSON 索引，核对演示记录。"""
from pathlib import Path
import json, sys, math, unicodedata, re
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build'
I=ROOT/'interfaces'
source=(I/'接口字段设计.md').read_text().split('## ')
groups={g['id']:g for g in json.loads((I/'接口草案.json').read_text())['operations']}
def table(n):
    return [list(map(str.strip,r[1:-1].split('|'))) for r in source[n].splitlines() if r.startswith('|')][2:]
head,ops,fields,sets=map(table,[1,2,3,4])
catalog={k:dict(type=t,meaning=m,example=x,origin=c) for k,t,m,x,c in fields}
assert len(catalog)==len(fields)
keys=set()
def fieldlist(s):
    return {x.rstrip('*'):x.endswith('*') for x in s.split() if x!='—'}
actions=[]
lines=[]
for g,action,req,res,rule,fn in ops:
    item=dict(interface_id=g,operation=action,request=fieldlist(req),response=fieldlist(res),
              rule=rule,code=fn,peers=groups[g]['peers'],basis=groups[g]['basis'])
    actions.append(item)
    for side in ['request','response']:
        for k,required in item[side].items():
            keys.add(k)
            x=catalog[k]
            lines.append([g,action,'请求' if side=='request' else '回执',k,x['type'],'必填' if required else '按条件',
                          x['meaning'],x['example'],x['origin']])
assert {o['interface_id'] for o in actions} == set(groups) and keys|{'part_name'}==set(catalog),keys^set(catalog)

def validate(samples):
    for r in samples:
        for s in r['steps']:
            q,a=s['request'],s['response']
            item,=[op for op in actions if op['interface_id']==q['interface_id'] and q['operation'] in op['operation'].split(' / ')]
            assert q['request_id']==a['request_id']
            for name,row,label in [('request',q,'请求'),('response',a,'回执')]:
                valid={k:k!='error_name' or bool(row.get('error')) for d,k,*_ in head if d in (label,'双向')}|item[name]
                assert not set(row)-set(valid),(item['operation'],set(row)-set(valid))
                if name=='request' or a['status']=='complete':
                    assert not {k for k,v in valid.items() if v}-set(row),row
                for k,v in row.items():
                    typ=catalog[k]['type'] if k in catalog else next(t[2] for t in head if t[1]==k)
                    if typ.startswith('u'):assert type(v)==int and 0<=v<2**int(typ[1:])
                    elif typ=='i32':assert type(v)==int and -(2**31)<=v<2**31
                    elif typ=='布尔':assert type(v)==bool
                    elif typ in ['文本','枚举']:assert isinstance(v,str)
                    elif '数组' in typ:assert isinstance(v,list)
            for job in s.get('internal',{}).get('write_at',[]):
                assert set(job)==set(next(op for op in actions if op['interface_id']=='E03')['request'])
                assert job['parent_request_id']==q['request_id'] and job['buffer_offset_bytes']==job['file_offset_bytes']-q['file_offset_bytes']
                assert job['part'].keys()=={'part_name','media_id','fs_uuid','generation'}
            if 'missing_ranges' in a:
                assert a['readable_bytes']+a['missing_bytes']==a['confirmed_bytes']

def make_excel(steps):
    sys.path.insert(0,str(ROOT/'.diagram-deps'))
    import xlsxwriter
    book=xlsxwriter.Workbook(OUT/'接口字段对照表.xlsx')
    def fmt(**kw):return book.add_format(dict(font_name='Microsoft YaHei',font_size=11,valign='vcenter',text_wrap=True,**kw))
    title=fmt(bold=True,bg_color='#202222',font_color='#ffffff')
    info=fmt(bg_color='#eaece9',font_color='#252825')
    cells=[fmt(bg_color=c,bottom=1,bottom_color='#dddddd') for c in ['#ffffff','#f6f7f6']]
    def sheet(name,note,widths,labels,items,freeze=1):
        t=book.add_worksheet(name);t.hide_gridlines(2);t.set_zoom(90)
        t.set_landscape();t.fit_to_pages(1,0);t.repeat_rows(0,1)
        t.merge_range(0,0,0,len(widths)-1,note,info);t.set_row(0,36)
        for j,w in enumerate(widths):t.set_column(j,j,w)
        t.write_row(1,0,labels,title);t.set_row(1,30)
        for i,data in enumerate(items,2):
            assert len(data)==len(widths)==len(labels)
            t.write_row(i,0,data,cells[i%2])
            def units(s):return sum(2 if unicodedata.east_asian_width(c) in ('F','W','A') else 1.15 for c in str(s))
            h=max(sum(max(1,math.ceil(units(v)/(w*.82))) for v in str(txt).splitlines()) for txt,w in zip(data,widths))
            t.set_row(i,12+19*h)
        t.freeze_panes(2,freeze);t.autofilter(1,0,len(items)+1,len(widths)-1)
    sheet('先看一笔业务','四分支 · 同步失败与重试　按请求号读。查询有自己的编号，查的是 target_request_id。',[10,22,13,20,18,45,66],
          ['步骤','接口','请求号','动作','累计确认 / 字节','处理结果','说明'],
          [[i,s['code'],s['request']['request_id'],s['request']['operation'],s['confirmed'],s['title'],s['detail']] for i,s in enumerate(steps,1)])
    sheet('操作索引','星号为必填。请求和回执都要加公共头。演示仅覆盖“代码位置”列所列的功能。',[10,30,28,41,41,48,38,32],
          ['组号','操作','交接双方','请求字段','成功回执字段','条件和异常','代码位置','方案位置'],
          [[g,op,groups[g]['peers'],q.replace(' ','\n'),a.replace(' ','\n'),rule,fn,groups[g]['basis']] for g,op,q,a,rule,fn in ops],2)
    sheet('逐字段查询','筛选接口编号，再按请求或回执查字段。条件见操作索引。示例值用于解释单位，不作默认值。',[10,27,11,30,16,12,48,25,32],
          ['组号','操作','方向','字段名','类型','填写条件','含义','示例','旧名或代码成员'],lines,2)
    sheet('公共头','每次调用均使用。error_name 仅在 error 非零时要求填写。',[12,26,14,70,23],['方向','字段名','类型','规则','示例'],head)
    sheet('字段字典','按字段查含义，最后一列可查旧名称。版本、请求号和累计进度分别记录。',[31,18,62,26,40],
          ['字段名','类型','含义','示例','旧名或代码成员'],fields)
    sheet('组合字段','数组中的每一个元素均按本行定义。',[38,66,62],['名称','包含字段','规则'],sets)
    book.close()

if __name__=='__main__':
    from demo import run, MODES
    samples=[run(OUT/'flow',m,w,s,n) for m in MODES for w in (4,2) for s,n in ((3,7),(18,8),(24,8))]
    validate(samples)
    record=next(r for r in samples if r['mode']=='retry' and r['width']==4)
    make_excel(record['steps'])
    act=[dict(o,operation=verb) for o in actions for verb in o['operation'].split(' / ')]
    (OUT/'接口字段索引.json').write_text(json.dumps(dict(api_version=1,required_rule='true 表示必填，false 按条件填写。回执必填项指成功路径。',header=[dict(direction=d,field=k,type=t,rule=m,example=x) for d,k,t,m,x in head],fields=catalog,objects=sets,actions=act),ensure_ascii=False,indent=2))
    print(len(groups),'groups',len(act),'actions',len(lines),'field mappings',len(fields),'business fields',sum(len(r['steps']) for r in samples),'steps checked')
