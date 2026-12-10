"""从自有 MASM FRAME 源生成固定网关与异常展开数据；不装载目标 DLL。"""
from pathlib import Path
import argparse,struct,subprocess
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--assembler',required=True);args=p.parse_args()
work=ROOT/'work/native_decrypt_gateway';work.mkdir(parents=True,exist_ok=True)
obj=work/'gateway.obj'
subprocess.run([args.assembler,'/nologo','/c',f'/Fo{obj}',str(ROOT/'src/gateways/native_decrypt.asm')],check=True)
b=obj.read_bytes();sections={}
for i in range(struct.unpack_from('<H',b,2)[0]):
    off=20+40*i;name=b[off:off+8].split(b'\0')[0].decode();size,at=struct.unpack_from('<II',b,off+16);sections[name]=b[at:at+size]
code=sections['.text$mn'];unwind=sections['.xdata'];marker=b'\x11'*8
assert code.count(marker)==1
worker=code.index(marker);image=bytearray(code);image.extend(b'\0'*(-len(image)%4));uoff=len(image);image.extend(unwind);image.extend(b'\0'*(-len(image)%4));table=len(image);image.extend(struct.pack('<III',0,len(code),uoff))
text='// MASM FRAME: native_decrypt.asm；当前调用原样转发；重放原有符号状态分支。\nstatic const u8 native_decrypt_gateway[]={'+','.join(f'0x{x:02x}' for x in image)+'};\n'+f'static constexpr u32 native_decrypt_worker_offset={worker},native_decrypt_table_offset={table};\n'
(ROOT/'src/native_decrypt_gateway.inc').write_text(text,encoding='utf-8')
