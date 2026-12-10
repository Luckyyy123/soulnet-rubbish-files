option casemap:none
.code
NativeDecryptFixture PROC FRAME
push r14
.pushreg r14
push rbp
.pushreg rbp
push rbx
.pushreg rbx
push rdi
.pushreg rdi
sub rsp, 58h
.allocstack 58h
.endprolog
mov r10, [rsp+0A0h]
mov [rsp+20h], r10
mov r10, [rsp+0A8h]
mov [rsp+28h], r10
mov r10, [rsp+0B0h]
mov [rsp+30h], r10
mov r10, [rsp+0B8h]
mov rbx, [r10+20h]
mov rdi, [r10+30h]
lea rbp, [r10+68h]
mov r14, [r10]
inc r14
mov rax, [r10+8]
mov r11, [r10+10h]
call r11
return_here LABEL BYTE
nop
nop
mov r11d, 0
jmp common_return
db (1Dh - ($-return_here)) dup(90h)
mov r11d, 1
common_return:
mov r10, [rsp+0B8h]
mov [r10+18h], r11
add rsp, 58h
pop rdi
pop rbx
pop rbp
pop r14
ret
NativeDecryptFixture ENDP
END
