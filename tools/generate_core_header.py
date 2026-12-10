"""Regenerate declarations from preserved C; --check verifies without writing."""
from pathlib import Path
import re, sys
root=Path(__file__).resolve().parent.parent
source=(root/'src/legacy/defense_core.c').read_text(encoding='utf-8')
clean=re.sub(r'/\*.*?\*/|//[^\n]*','',source,flags=re.S)
defines=re.findall(r'^#define[^\n]*',clean,flags=re.M)
clean=re.sub(r'^#[^\n]*','',clean,flags=re.M)
types=[];functions=[];i=0
while i<len(clean):
    while i<len(clean) and clean[i].isspace():i+=1
    if i==len(clean):break
    begin=i
    while i<len(clean) and clean[i] not in ';{':i+=1
    if i==len(clean):raise ValueError('Unterminated declaration')
    if clean[i]==';':
        text=clean[begin:i+1].strip();i+=1
        if text.startswith('typedef'):types.append(text)
        elif not text.startswith('static'):functions.append(text)
        continue
    signature=clean[begin:i].strip();depth=1;i+=1
    while depth:
        if clean[i]=='{':depth+=1
        elif clean[i]=='}':depth-=1
        i+=1
    if signature.startswith('typedef'):
        while clean[i]!=';':i+=1
        i+=1;types.append(clean[begin:i].strip())
    elif not signature.startswith('static'):functions.append(signature+';')
out='/* Generated declarations for the preserved C core; x64 ABI. */\n#pragma once\n#ifdef __cplusplus\nextern "C" {\n#endif\n'
out+='\n'.join(defines+types+list(dict.fromkeys(functions)))+'\n#ifdef __cplusplus\n}\n#endif\n'
header=root/'include/rf/core.h'
if '--check' in sys.argv:
    if header.read_text(encoding='utf-8')!=out:raise SystemExit('Header differs: regenerate it')
    print('Header matches preserved C source')
else:header.write_text(out,encoding='utf-8',newline='\n')
