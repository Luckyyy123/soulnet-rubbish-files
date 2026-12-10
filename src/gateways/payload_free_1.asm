option casemap:none
.code
payload_free_gate PROC FRAME
; 覆盖窗口从原MOV开始，原CALL4返回地址留在补丁外。
mov rcx,rax
sub rsp,0c8h
.allocstack 0c8h
.endprolog
mov [rsp+20h],rcx
mov [rsp+28h],rdx
mov [rsp+30h],r8
mov [rsp+38h],r9
mov [rsp+40h],r10
mov [rsp+48h],r11
mov [rsp+50h],rax
movdqu [rsp+60h],xmm0
movdqu [rsp+70h],xmm1
movdqu [rsp+80h],xmm2
movdqu [rsp+90h],xmm3
movdqu [rsp+0a0h],xmm4
movdqu [rsp+0b0h],xmm5
mov rcx,rdx
mov rax,1111111111111111h
call rax
movdqu xmm0,[rsp+60h]
movdqu xmm1,[rsp+70h]
movdqu xmm2,[rsp+80h]
movdqu xmm3,[rsp+90h]
movdqu xmm4,[rsp+0a0h]
movdqu xmm5,[rsp+0b0h]
mov rcx,[rsp+20h]
mov rdx,[rsp+28h]
mov r8,[rsp+30h]
mov r9,[rsp+38h]
mov r10,[rsp+40h]
mov r11,[rsp+48h]
mov rax,[rsp+50h]
call qword ptr [r8+68h]
; 返回到原后随MOV之前；它不在覆盖窗口内，自然由游戏执行。
add rsp,0c8h
ret
payload_free_gate ENDP
END
