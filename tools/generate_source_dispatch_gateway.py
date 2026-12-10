"""编译来源入口网关和展开清理叶跳板；不安装或运行目标代码。"""
from pathlib import Path
import argparse, struct, subprocess, json, hashlib
root=Path(__file__).resolve().parents[1]
a=argparse.ArgumentParser();a.add_argument('--assembler',required=True);args=a.parse_args()
work=root/'work/source_dispatch_gateway';work.mkdir(parents=True,exist_ok=True)
obj=work/'source_dispatch.obj'
subprocess.run([args.assembler,'/nologo','/c',f'/Fo{obj}',str(root/'src/gateways/source_dispatch.asm')],check=True)
b=obj.read_bytes();assert struct.unpack_from('<H',b,0)[0]==0x8664
sections={};by_index={}
for i in range(struct.unpack_from('<H',b,2)[0]):
 o=20+40*i;name=b[o:o+8].split(b'\0')[0].decode();size,at,rel=struct.unpack_from('<III',b,o+16);count=struct.unpack_from('<H',b,o+32)[0]
 sections[name]=(b[at:at+size],rel,count);by_index[i+1]=name
code=sections['.text$mn'][0]
assert sections['.text$mn'][2]==0
markers={name:bytes([byte])*8 for name,byte in [('WorkerOffset',0x11),('ThunkPointerOffset',0x22),('HandlerPointerOffset',0x33)]}
assert all(code.count(marker)==1 for marker in markers.values())
xbase=(len(code)+3)&~3;symbols=struct.unpack_from('<I',b,8)[0]
def relocate(name):
 raw,rel,count=sections[name];raw=bytearray(raw)
 for i in range(count):
  off,symbol,kind=struct.unpack_from('<IIH',b,rel+i*10);assert kind==3 and off+4<=len(raw)
  so=symbols+symbol*18;value=struct.unpack_from('<I',b,so+8)[0];section=struct.unpack_from('<h',b,so+12)[0]
  target=by_index[section];assert target in ('.text$mn','.xdata')
  value+=0 if target=='.text$mn' else xbase
  old=struct.unpack_from('<I',raw,off)[0];struct.pack_into('<I',raw,off,old+value)
 return raw
xdata=relocate('.xdata');pdata=relocate('.pdata');assert len(pdata)==24
rows=[struct.unpack_from('<III',pdata,i) for i in (0,12)]
assert rows[0][0]==0 and rows[0][1]==rows[1][0] and rows[1][1]<len(code)
# 两张函数表后剩余代码必须恰为12字节的叶handler跳板。
handler=rows[1][1];assert code[handler:]==b'\x48\xb8'+b'\x33'*8+b'\xff\xe0'
assert xdata[:8]==bytes.fromhex('010c02000c011100')
assert xdata[8:16]==bytes.fromhex('1909010004620000')
assert struct.unpack_from('<I',xdata,16)[0]==handler
for start,end,unwind in rows:
 assert start<end<=len(code) and xbase<=unwind<xbase+len(xdata)
image=bytearray(code);image.extend(b'\0'*(xbase-len(image)));image.extend(xdata);image.extend(b'\0'*(-len(image)%4));table=len(image);image.extend(pdata)
text='#pragma once\n#include <cstdint>\nnamespace rf::source_gateway {\n'
text+='inline constexpr std::uint32_t CallAbi=2,CallBytes=88;\n'
text+='inline constexpr std::uint32_t SiteRva=0x19957eb;\n'
text+='inline constexpr std::uint8_t OriginalSite[]={0x48,0x89,0x44,0x24,0x20,0x41,0xff,0xd2};\n'
text+='inline constexpr std::uint8_t Boundaries[]={0,5};\n'
text+='inline constexpr std::uint8_t Image[]={'+','.join(f'0x{v:02x}' for v in image)+'};\n'
values={name:code.index(marker) for name,marker in markers.items()}
values.update(ThunkEntry=rows[1][0],HandlerEntry=handler,FunctionTableOffset=table,FunctionCount=2)
for name,value in values.items():text+=f'inline constexpr std::uint32_t {name}={value};\n'
text+='}\n';(root/'src/source_dispatch_gateway.inc').write_text(text,encoding='utf-8')
report={'code_bytes':len(code),'image_bytes':len(image),'runtime_functions':rows,'unwind_count':2,'thunk_handler_flags':3,'handler_entry':handler,'code_relocations':0,'xdata_relocations':sections['.xdata'][2],'object_sha256':hashlib.sha256(b).hexdigest(),'image_sha256':hashlib.sha256(image).hexdigest(),'production_installed':False,'native_execution':False}
(work/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8');print(json.dumps(report))
