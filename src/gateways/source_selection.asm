option casemap:none
.code
source_selection_gate PROC FRAME
sub rsp,78h
.allocstack 78h
.endprolog
mov [rsp+20h],rcx
mov [rsp+28h],rdx
mov [rsp+30h],r8
mov [rsp+38h],rdi
mov [rsp+40h],rbx
mov [rsp+48h],r14
mov [rsp+50h],rsi
lea r10,[rsp+78h]
mov [rsp+58h],r10
mov r10,2222222222222222h
mov [rsp+60h],r10
lea rcx,[rsp+20h]
mov rax,1111111111111111h
call rax
add rsp,78h
ret
source_selection_gate ENDP
END
