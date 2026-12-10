option casemap:none
extern ProbeCommit:qword
extern ProbeFifth:qword
extern ProbeAfter:proc
.code
public ProbeCall
ProbeCall PROC FRAME
push rsi
.pushreg rsi
sub rsp,30h
.allocstack 30h
.endprolog
mov r11,rcx
mov rcx,rdx
mov rdx,r8
mov r8,r9
mov r9,[rsp+60h]
mov rax,[rsp+68h]
mov [rsp+20h],rax
mov rsi,[rsp+70h]
call r11
add rsp,30h
pop rsi
ret
ProbeCall ENDP
public ProbeInsert
ProbeInsert PROC FRAME
push rbx
.pushreg rbx
push rsi
.pushreg rsi
push rdi
.pushreg rdi
sub rsp,20h
.allocstack 20h
.endprolog
mov rbx,rcx
mov rsi,rdx
mov rdi,[rbx+8]
mov rax,[rsp+60h]
mov [ProbeFifth],rax
mov ecx,11
rep movsq
call qword ptr [ProbeCommit]
call ProbeAfter
mov rax,123456789abcdef0h
add rsp,20h
pop rdi
pop rsi
pop rbx
ret
ProbeInsert ENDP
extern ProbeBatchGate:qword
extern ProbeLookupGate:qword
extern ProbeFragmentGate:qword
extern ProbeInputReturn:qword
extern ProbeBadLength:dword
extern ProbeBetweenInput:proc
extern ProbeRetryGate:qword
extern ProbeRetrySeen:proc
public ProbeWorker
ProbeWorker PROC FRAME
push rbp
.pushreg rbp
push rsi
.pushreg rsi
push rdi
.pushreg rdi
push r12
.pushreg r12
push r13
.pushreg r13
push r14
.pushreg r14
push r15
.pushreg r15
sub rsp,90h
.allocstack 90h
.endprolog
lea rbp,[rsp+69h]
mov rsi,rcx
xor eax,eax
mov [rbp-1],rax
mov [rbp+7],rax
mov [rbp+0fh],rax
lea rcx,[rbp-1]
xor edx,edx
mov r8,[rsi+2b0h]
mov r9,[rsi+2b8h]
call qword ptr [ProbeBatchGate]
mov rax,[rsi+2b0h]
mov [rsi+2b8h],rax
mov rdx,[rbp-1]
mov r8d,[rdx+40h]
mov r9,[rdx+48h]
mov eax,[rdx+50h]
mov [rsp+20h],rax
mov rcx,1122h
call ProbeReceive
 test al,al
 jnz worker_done
 mov rdx,[rbp-1]
 dec dword ptr [rdx+54h]
 lea rcx,[rsi+2b0h]
 call qword ptr [ProbeRetryGate]
 call ProbeRetrySeen
worker_done:
mov rax,123456789abcdef0h
add rsp,90h
pop r15
pop r14
pop r13
pop r12
pop rdi
pop rsi
pop rbp
ret
ProbeWorker ENDP
ProbeReceive PROC FRAME
mov [rsp+8],rbx
.savereg rbx,30h
mov [rsp+10h],rbp
.savereg rbp,38h
mov [rsp+18h],rsi
.savereg rsi,40h
push rdi
.pushreg rdi
sub rsp,20h
.allocstack 20h
.endprolog
mov rdi,rcx
mov rbp,r9
mov rbx,rdx
xor esi,esi
cmp r8d,2
sete sil
mov rdx,rbx
mov rcx,rdi
call qword ptr [ProbeLookupGate]
mov [rsp+20h],rax
call ProbeBetweenInput
mov rax,[rsp+20h]
test rax,rax
jz receive_done
mov r9d,[rbx+50h]
add r9d,[ProbeBadLength]
mov r8,rbp
mov edx,esi
mov rcx,rax
call qword ptr [ProbeFragmentGate]
mov [ProbeInputReturn],rax
mov al,1
receive_done:
mov rbx,[rsp+30h]
mov rbp,[rsp+38h]
mov rsi,[rsp+40h]
add rsp,20h
pop rdi
ret
ProbeReceive ENDP
end
