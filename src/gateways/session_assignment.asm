option casemap:none
.code
session_assignment_gate PROC FRAME
sub rsp,28h
.allocstack 28h
.endprolog
; 原197B479传RCX=serial单元、EDX=新serial；RBX为实际session。
mov r8,rbx
mov r9,2222222222222222h
mov rax,1111111111111111h
call rax
add rsp,28h
ret
session_assignment_gate ENDP
END
