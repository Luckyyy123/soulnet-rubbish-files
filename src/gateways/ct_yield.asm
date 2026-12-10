option casemap:none
.code
gate PROC FRAME
sub rsp, 0E8h
.allocstack 0E8h
.endprolog
mov [rsp+20h], rax
mov [rsp+28h], rcx
mov [rsp+30h], rdx
mov [rsp+38h], r8
mov [rsp+40h], r9
mov [rsp+48h], r10
mov [rsp+50h], r11
pushfq
pop qword ptr [rsp+58h]
movdqu [rsp+060h], xmm0
movdqu [rsp+070h], xmm1
movdqu [rsp+080h], xmm2
movdqu [rsp+090h], xmm3
movdqu [rsp+0A0h], xmm4
movdqu [rsp+0B0h], xmm5
movzx ecx, byte ptr [rsp+20h]
mov rax, 1111111111111111h
call rax
mov [rsp+0E8h], rax
movdqu xmm0, [rsp+060h]
movdqu xmm1, [rsp+070h]
movdqu xmm2, [rsp+080h]
movdqu xmm3, [rsp+090h]
movdqu xmm4, [rsp+0A0h]
movdqu xmm5, [rsp+0B0h]
push qword ptr [rsp+58h]
popfq
mov rax, [rsp+20h]
mov rcx, [rsp+28h]
mov rdx, [rsp+30h]
mov r8, [rsp+38h]
mov r9, [rsp+40h]
mov r10, [rsp+48h]
mov r11, [rsp+50h]
add rsp, 0E8h
ret
gate ENDP
END
