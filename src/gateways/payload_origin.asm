option casemap:none
.code
payload_origin_gate PROC FRAME
sub rsp,68h
.allocstack 68h
.endprolog
; DFA59A处RCX=新payload，RDX=原输入，R8D=长度，RSI=context，EDI=channel。
mov [rsp+20h],rcx
mov [rsp+28h],rdx
mov [rsp+30h],r8
mov [rsp+38h],rsi
mov [rsp+40h],rdi
lea r10,[rsp+68h]
mov [rsp+48h],r10
mov r10,2222222222222222h
mov [rsp+50h],r10
lea rcx,[rsp+20h]
mov rax,1111111111111111h
call rax
add rsp,68h
ret
payload_origin_gate ENDP
END
