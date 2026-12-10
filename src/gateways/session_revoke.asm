option casemap:none
.code
session_revoke_gate PROC FRAME
sub rsp,28h
.allocstack 28h
.endprolog
; 原197D400只消费RCX=session；必须在它处理peer容器前失效旧诊断。
mov [rsp+20h],rcx
mov rax,1111111111111111h
call rax
mov rcx,[rsp+20h]
mov rax,2222222222222222h
call rax
; 原生RAX直接返回，异常沿标准FRAME继续展开，不伪造清理完成。
add rsp,28h
ret
session_revoke_gate ENDP
END
