"""生成原payload释放前关闭观察网关；只处理带静态边界的COFF。"""
from pathlib import Path
import argparse,subprocess,struct,json,hashlib
r=Path(__file__).resolve().parents[1]
a=argparse.ArgumentParser();a.add_argument('--assembler',required=True);a.add_argument('--kind',type=int,choices=range(4),required=True);args=a.parse_args();kind=args.kind;name='payload_free_'+str(kind)
w=r/('work/'+name+'_gateway');w.mkdir(parents=True,exist_ok=True);obj=w/(name+'.obj')
subprocess.run([args.assembler,'/nologo','/c',f'/Fo{obj}',str(r/('src/gateways/'+name+'.asm'))],check=True)
b=obj.read_bytes();assert struct.unpack_from('<H',b)[0]==0x8664
secs={};idx={}
for i in range(struct.unpack_from('<H',b,2)[0]):
 o=20+40*i;n=b[o:o+8].split(b'\0')[0].decode();z,t,rel=struct.unpack_from('<III',b,o+16);cnt=struct.unpack_from('<H',b,o+32)[0];secs[n]=(b[t:t+z],rel,cnt);idx[i+1]=n
code=secs['.text$mn'][0];assert secs['.text$mn'][2]==0
assert code.count(bytes([0x11])*8)==1
xb=(len(code)+3)&~3;syms=struct.unpack_from('<I',b,8)[0]
def fix(n):
 raw,at,cnt=secs[n];raw=bytearray(raw)
 for i in range(cnt):
  off,sym,kind=struct.unpack_from('<IIH',b,at+i*10);assert kind==3
  so=syms+sym*18;value=struct.unpack_from('<I',b,so+8)[0];section=idx[struct.unpack_from('<h',b,so+12)[0]];assert section in ('.text$mn','.xdata')
  struct.pack_into('<I',raw,off,struct.unpack_from('<I',raw,off)[0]+value+(xb if section=='.xdata' else 0))
 return raw
xd=fix('.xdata');pd=fix('.pdata');assert len(pd)==12 and xd==bytes.fromhex('010a02000a011900')
start,end,unwind=struct.unpack('<III',pd);assert start==0 and end==len(code) and unwind==xb
image=bytearray(code)+bytes(xb-len(code))+xd;table=len(image);image+=pd
s='#pragma once\n#include <cstdint>\nnamespace rf::'+name+'_gateway {\n'
site,original=[(0xdfa62b,'488bc841ff5068'),(0xdfb712,'488bc841ff5068'),(0xdf6a9a,'488bc841ff5068'),(0xdf6b68,'488bc841ff5068')][kind]
s+=f'inline constexpr std::uint32_t SiteRva=0x{site:x};\n'
s+='inline constexpr std::uint8_t OriginalSite[]={'+','.join(hex(x) for x in bytes.fromhex(original))+'};\ninline constexpr std::uint8_t Boundaries[]={0,3};\n'
s+='inline constexpr std::uint8_t Image[]={'+','.join(f'0x{x:02x}' for x in image)+'};\n'
for n,v in [('WorkerOffset',code.index(bytes([0x11])*8)),('FunctionTableOffset',table)]:s+=f'inline constexpr std::uint32_t {n}={v};\n'
s+='}\n';(r/('src/'+name+'_gateway.inc')).write_text(s,encoding='utf-8')
(w/'verification.json').write_text(json.dumps({'code_bytes':len(code),'image_bytes':len(image),'function_table':table,'runtime_function':[start,end,unwind],'image_sha256':hashlib.sha256(image).hexdigest()}),encoding='utf-8')
print(name,'generated',len(image))
