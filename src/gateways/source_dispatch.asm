option casemap:none
.code
source_dispatch_unwind_stub PROTO
PUBLIC source_dispatch_gate, source_dispatch_thunk
source_dispatch_gate PROC FRAME
; 原19957EB写caller的第五参单元；不能把新网关的参数区误当原单元。
mov [rsp+28h], rax
sub rsp, 88h
.allocstack 88h
.endprolog
mov [rsp+20h], rcx
mov [rsp+28h], rdx
mov [rsp+30h], r8
mov [rsp+38h], r9
mov [rsp+40h], rax
mov [rsp+48h], rdi
mov [rsp+50h], r10
mov qword ptr [rsp+58h], 0
mov r11, 2222222222222222h
mov [rsp+60h], r11
lea r11, [rsp+0B0h]
mov [rsp+68h], r11
mov qword ptr [rsp+70h], 0
lea rcx, [rsp+20h]
mov rax, 1111111111111111h
call rax
add rsp, 88h
ret
source_dispatch_gate ENDP
source_dispatch_thunk PROC FRAME:source_dispatch_unwind_stub
sub rsp, 38h
.allocstack 38h
mov [rsp+30h], rcx
.endprolog
mov r11, rcx
mov rax, [r11+20h]
mov [rsp+20h], rax
mov rcx, [r11]
mov rdx, [r11+8]
mov r8, [r11+10h]
mov r9, [r11+18h]
mov r10, [r11+30h]
; P是接下来CALL压栈后的真实callback入口，供首次复制现场匹配。
lea rax, [rsp-8]
mov [r11+38h], rax
mov rax, [r11+20h]
call r10
; DF8870会原地改第五参低32位；正常返回时将实际参数单元原样写回。
; RAX保持原callback返回值，context快照不随该单元改变。
mov r10, [rsp+30h]
mov r11, [r10+48h]
mov r9, [rsp+20h]
mov [r11], r9
mov qword ptr [r10+50h], 1
add rsp, 38h
ret
source_dispatch_thunk ENDP
; xdata使用镜像内RVA；该叶跳板再转到模块内的类型正确清理函数。
source_dispatch_unwind_stub PROC
mov rax, 3333333333333333h
jmp rax
source_dispatch_unwind_stub ENDP
END
