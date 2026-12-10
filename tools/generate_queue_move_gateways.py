"""生成队列、worker、查找与重组调用观察网关；校验COFF和展开边界。"""
from pathlib import Path
import argparse,subprocess,struct,json,hashlib
r=Path(__file__).resolve().parents[1]
a=argparse.ArgumentParser();a.add_argument('--assembler',required=True);a.add_argument('--kind',type=int,choices=range(6),required=True);args=a.parse_args()
index=args.kind;kind='queue_move_'+str(index)
w=r/('work/'+kind+'_gateway');w.mkdir(parents=True,exist_ok=True);obj=w/(kind+'.obj')
subprocess.run([args.assembler,'/nologo','/c',f'/Fo{obj}',str(r/('src/gateways/'+kind+'.asm'))],check=True)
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
xd=fix('.xdata');pd=fix('.pdata')
count=2
assert len(pd)==12*count
entries=[struct.unpack_from('<III',pd,i*12) for i in range(count)]
assert entries[0][0]==0 and entries[-1][1]==len(code)
assert xd[:8]==bytes.fromhex('0107020007011100')
if count==2:assert xd[8:]==bytes.fromhex('0104010004620000')
else:assert len(xd)==8
for start,end,unwind in entries:assert 0<=start<end<=len(code) and xb<=unwind<xb+len(xd)
image=bytearray(code)+bytes(xb-len(code))+xd;table=len(image);image+=pd
s='#pragma once\n#include <cstdint>\nnamespace rf::'+kind+'_gateway {\n'
s+='inline constexpr std::uint32_t CallAbi=1,CallBytes=88;\n'
site,target,original=[(0xdfb4f6,0xdfc220,'e8 25 0d 00 00'),(0xdfb6e1,0xdfc220,'e8 3a 0b 00 00'),(0xdfb612,0xdf5160,'e8 49 9b ff ff'),(0xdf9278,0xdfb3b0,'e8 33 21 00 00'),(0x78dcc8,0x78bb90,'e8 c3 de ff ff'),(0x78dce1,0x792260,'e8 7a 45 00 00')][index]
s+=f'inline constexpr std::uint32_t SiteRva=0x{site:x},TargetRva=0x{target:x};\n'
s+='inline constexpr std::uint8_t OriginalSite[]={'+','.join('0x'+x for x in original.split())+'};\ninline constexpr std::uint8_t Boundaries[]={0};\n'
s+='inline constexpr std::uint8_t Image[]={'+','.join(f'0x{x:02x}' for x in image)+'};\n'
values=[('WorkerOffset',code.index(bytes([0x11])*8)),('NativeOffset',code.index(bytes([0x22])*8)),('FunctionTableOffset',table),('FunctionCount',count)]
if count==2:
 assert code.count(bytes([0x33])*8)==1
 values += [('ThunkPointerOffset',code.index(bytes([0x33])*8)),('ThunkOffset',entries[1][0])]
for n,v in values:s+=f'inline constexpr std::uint32_t {n}={v};\n'
s+='}\n';(r/('src/'+kind+'_gateway.inc')).write_text(s,encoding='utf-8')
(w/'verification.json').write_text(json.dumps({'code_bytes':len(code),'image_bytes':len(image),'function_table':table,'runtime_functions':entries,'image_sha256':hashlib.sha256(image).hexdigest()}),encoding='utf-8')
print(kind,'generated',len(image))
