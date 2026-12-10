option casemap:none
.code
gate PROC FRAME
sub rsp, 68h
.allocstack 68h
.endprolog
mov r10, [rsp+90h]
mov [rsp+20h], r10
mov r10, [rsp+98h]
mov [rsp+28h], r10
mov r10, [rsp+0A0h]
mov [rsp+30h], r10
mov r10, [rax+10h]
mov [rsp+38h], r10
movzx r10d, byte ptr [r14-1]
mov [rsp+40h], r10
; 本调用已按sender选中RBX成员；RDI仅作当前调用session值，不缓存指针。
mov [rsp+48h], rbx
mov r10, [rbp-40h]
mov [rsp+50h], r10
mov [rsp+58h], rdi
mov rax, 1111111111111111h
call rax
mov r11, [rsp+68h]
lea r10, [r11+2]
lea r11, [r11+1Dh]
test eax, eax
cmovns r10, r11
mov [rsp+68h], r10
add rsp, 68h
ret
gate ENDP
END
