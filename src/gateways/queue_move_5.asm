option casemap:none
.code
queue_move_gate PROC FRAME
sub rsp,88h
.allocstack 88h
.endprolog
mov [rsp+20h],rcx
mov [rsp+28h],rdx
mov [rsp+30h],r8
mov [rsp+38h],r9
mov r10,[rsp+0b0h]
mov [rsp+40h],r10
mov [rsp+48h],rsi
mov qword ptr [rsp+50h],6
lea r10,[rsp+88h]
mov [rsp+58h],r10
mov r10,2222222222222222h
mov [rsp+60h],r10
mov r10,3333333333333333h
mov [rsp+68h],r10
mov qword ptr [rsp+70h],0
lea rcx,[rsp+20h]
mov rax,1111111111111111h
call rax
add rsp,88h
ret
queue_move_gate ENDP
queue_move_thunk PROC FRAME
sub rsp,38h
.allocstack 38h
.endprolog
mov [rsp+30h],rcx
mov r10,rcx
mov rcx,[r10]
mov rdx,[r10+8]
mov r8,[r10+10h]
mov r9,[r10+18h]
mov rax,[r10+20h]
mov [rsp+20h],rax
; C++包装改变了栈，必须捕获本次原helper真实P，不套旧scope入口差。
lea rax,[rsp-8]
mov [r10+50h],rax
call qword ptr [r10+40h]
add rsp,38h
ret
queue_move_thunk ENDP
END
