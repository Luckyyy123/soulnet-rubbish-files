option casemap:none
EXTERN BsHealthCaptionText:PROC
EXTERN BsHealthCaptionOriginalOne:QWORD
EXTERN BsHealthCaptionOriginalTwo:QWORD
.code
PUBLIC BsHealthCaptionOne
PUBLIC BsHealthCaptionTwo
; 两处调用点分别用RSI/R15保存当前角色；不修改游戏非易失寄存器。
CAPTION MACRO procname, actorreg, original
procname PROC FRAME
    sub rsp, 0C8h
    .allocstack 0C8h
    .endprolog
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r8
    mov [rsp+38h], r9
    movdqu [rsp+60h], xmm0
    movdqu [rsp+70h], xmm1
    movdqu [rsp+80h], xmm2
    movdqu [rsp+90h], xmm3
    movdqu [rsp+0A0h], xmm4
    movdqu [rsp+0B0h], xmm5
    mov rcx, actorreg
    lea r9, [rsp+40h]
    call BsHealthCaptionText
    mov rcx, [rsp+20h]
    mov rdx, [rsp+40h]
    mov r8, [rsp+48h]
    mov r9, [rsp+38h]
    movdqu xmm0, [rsp+60h]
    movdqu xmm1, [rsp+70h]
    movdqu xmm2, [rsp+80h]
    movdqu xmm3, [rsp+90h]
    movdqu xmm4, [rsp+0A0h]
    movdqu xmm5, [rsp+0B0h]
    call QWORD PTR [original]
    add rsp, 0C8h
    ret
procname ENDP
ENDM
CAPTION BsHealthCaptionOne, rsi, BsHealthCaptionOriginalOne
CAPTION BsHealthCaptionTwo, r15, BsHealthCaptionOriginalTwo
EXTERN BsDisplayNickname:PROC
PUBLIC BsNativeNickname
; Called in place of LEA RCX,[RSP+60h]. Preserve live volatile state and flags.
BsNativeNickname PROC FRAME
    pushfq
    .allocstack 8
    lea rsp,[rsp-0B0h]
    .allocstack 0B0h
    .endprolog
    mov [rsp+20h],rax
    mov [rsp+28h],r8
    mov [rsp+30h],r9
    mov [rsp+38h],r10
    mov [rsp+40h],r11
    movdqu [rsp+50h],xmm0
    movdqu [rsp+60h],xmm1
    movdqu [rsp+70h],xmm2
    movdqu [rsp+80h],xmm3
    movdqu [rsp+90h],xmm4
    movdqu [rsp+0A0h],xmm5
    mov rcx,rbx
    call BsDisplayNickname
    mov rdx,rax
    mov rax,[rsp+20h]
    mov r8,[rsp+28h]
    mov r9,[rsp+30h]
    mov r10,[rsp+38h]
    mov r11,[rsp+40h]
    movdqu xmm0,[rsp+50h]
    movdqu xmm1,[rsp+60h]
    movdqu xmm2,[rsp+70h]
    movdqu xmm3,[rsp+80h]
    movdqu xmm4,[rsp+90h]
    movdqu xmm5,[rsp+0A0h]
    lea rsp,[rsp+0B0h]
    popfq
    lea rcx,[rsp+68h]
    ret
BsNativeNickname ENDP
END
