"""生成入口到payload复制调用观察网关；只处理带静态边界的COFF。"""
from pathlib import Path
import argparse,subprocess,struct,json,hashlib
r=Path(__file__).resolve().parents[1]
a=argparse.ArgumentParser();a.add_argument('--assembler',required=True);args=a.parse_args()
w=r/'work/payload_origin_gateway';w.mkdir(parents=True,exist_ok=True);obj=w/'payload_origin.obj'
subprocess.run([args.assembler,'/nologo','/c',f'/Fo{obj}',str(r/'src/gateways/payload_origin.asm')],check=True)
b=obj.read_bytes();assert struct.unpack_from('<H',b)[0]==0x8664
secs={};idx={}
for i in range(struct.unpack_from('<H',b,2)[0]):
 o=20+40*i;n=b[o:o+8].split(b'\0')[0].decode();z,t,rel=struct.unpack_from('<III',b,o+16);cnt=struct.unpack_from('<H',b,o+32)[0];secs[n]=(b[t:t+z],rel,cnt);idx[i+1]=n
code=secs['.text$mn'][0];assert secs['.text$mn'][2]==0
assert code.count(bytes([0x11])*8)==1 and code.count(bytes([0x22])*8)==1
xb=(len(code)+3)&~3;syms=struct.unpack_from('<I',b,8)[0]
def fix(n):
 raw,at,cnt=secs[n];raw=bytearray(raw)
 for i in range(cnt):
  off,sym,kind=struct.unpack_from('<IIH',b,at+i*10);assert kind==3
  so=syms+sym*18;value=struct.unpack_from('<I',b,so+8)[0];section=idx[struct.unpack_from('<h',b,so+12)[0]];assert section in ('.text$mn','.xdata')
  struct.pack_into('<I',raw,off,struct.unpack_from('<I',raw,off)[0]+value+(xb if section=='.xdata' else 0))
 return raw
xd=fix('.xdata');pd=fix('.pdata');assert len(pd)==12 and xd==bytes.fromhex('0104010004c20000')
start,end,unwind=struct.unpack('<III',pd);assert start==0 and end==len(code) and unwind==xb
image=bytearray(code)+bytes(xb-len(code))+xd;table=len(image);image+=pd
s='#pragma once\n#include <cstdint>\nnamespace rf::payload_origin_gateway {\n'
s+='inline constexpr std::uint32_t CallAbi=1,CallBytes=56;\n'
s+='inline constexpr std::uint32_t SiteRva=0xdfa59a,TargetRva=0x1fd0f30;\n'
s+='inline constexpr std::uint8_t OriginalSite[]={0xe8,0x91,0x69,0x1d,0x01};\ninline constexpr std::uint8_t Boundaries[]={0};\n'
s+='inline constexpr std::uint8_t Image[]={'+','.join(f'0x{x:02x}' for x in image)+'};\n'
for n,v in [('WorkerOffset',code.index(bytes([0x11])*8)),('NativeOffset',code.index(bytes([0x22])*8)),('FunctionTableOffset',table)]:s+=f'inline constexpr std::uint32_t {n}={v};\n'
s+='}\n';(r/'src/payload_origin_gateway.inc').write_text(s,encoding='utf-8')
(w/'verification.json').write_text(json.dumps({'code_bytes':len(code),'image_bytes':len(image),'function_table':table,'runtime_function':[start,end,unwind],'image_sha256':hashlib.sha256(image).hexdigest()}),encoding='utf-8')
print('binding gateway generated',len(image))
