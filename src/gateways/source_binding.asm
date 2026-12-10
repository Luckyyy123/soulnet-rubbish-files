option casemap:none
.code
source_binding_gate PROC FRAME
sub rsp,28h
.allocstack 28h
.endprolog
; 原197BF66仅消费vector/descriptor；RDI是原caller保存的具体session。
mov r8,rdi
mov r9,2222222222222222h
mov rax,1111111111111111h
call rax
add rsp,28h
ret
source_binding_gate ENDP
END
