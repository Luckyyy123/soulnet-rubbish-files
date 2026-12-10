option casemap:none
.code
source_dequeue_gate PROC FRAME
sub rsp,78h
.allocstack 78h
.endprolog
mov [rsp+20h],rcx
mov [rsp+28h],rdx
mov [rsp+30h],r8
mov [rsp+38h],r9
mov [rsp+40h],rsi
mov [rsp+48h],rbp
mov r10,2222222222222222h
mov [rsp+50h],r10
mov r10,3333333333333333h
mov [rsp+58h],r10
mov qword ptr [rsp+60h],0
lea rcx,[rsp+20h]
mov rax,1111111111111111h
call rax
add rsp,78h
ret
source_dequeue_gate ENDP
source_dequeue_thunk PROC FRAME
sub rsp,28h
.allocstack 28h
.endprolog
mov [rsp+20h],rcx
mov r10,rcx
mov rcx,[r10]
mov rdx,[r10+8]
mov r8,[r10+10h]
mov r9,[r10+18h]
; P必须由紧邻原helper的真实CALL计算，不能由C++栈猜测。
lea rax,[rsp-8]
mov [r10+40h],rax
call qword ptr [r10+30h]
add rsp,28h
ret
source_dequeue_thunk ENDP
END
