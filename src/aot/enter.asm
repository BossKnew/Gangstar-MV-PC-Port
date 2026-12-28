; Win64 boundary for the statically translated, fixed i386 image.
; r12d=esp, r13d=dispatch budget, r14=Context, r15=guest data base.
; r9 points at the only indirect branch dispatcher. Neither EIP nor any
; pointer read from guest memory is ever used as a host branch address.
option casemap:none
EXTERN GmvCode:BYTE
EXTERN GmvIndex:DWORD
PUBLIC GmvEnter

.code
GmvEnter PROC FRAME
    push rbx
    .pushreg rbx
    push rsi
    .pushreg rsi
    push rdi
    .pushreg rdi
    push rbp
    .pushreg rbp
    push r12
    .pushreg r12
    push r13
    .pushreg r13
    push r14
    .pushreg r14
    push r15
    .pushreg r15
    sub rsp, 552
    .allocstack 552
    fxsave [rsp+32]
    ; Restore the nonvolatile vector registers during an SEH unwind too.
    .savexmm128 xmm6,288
    .savexmm128 xmm7,304
    .savexmm128 xmm8,320
    .savexmm128 xmm9,336
    .savexmm128 xmm10,352
    .savexmm128 xmm11,368
    .savexmm128 xmm12,384
    .savexmm128 xmm13,400
    .savexmm128 xmm14,416
    .savexmm128 xmm15,432
    .endprolog
    mov r14,rcx
    mov r15,[r14+40]
    mov r13d,[r14+560]
    fxrstor [r14+48]
    mov eax,[r14]
    mov ebx,[r14+4]
    mov ecx,[r14+8]
    mov edx,[r14+12]
    mov esi,[r14+16]
    mov edi,[r14+20]
    mov ebp,[r14+24]
    mov r12d,[r14+28]
    mov r11d,[r14+32]
    lea r9,dispatch
    mov r8d,[r14+36]
    call loadGuestFlags
    call r9
    mov [r14],eax
    mov [r14+4],ebx
    mov [r14+8],ecx
    mov [r14+12],edx
    mov [r14+16],esi
    mov [r14+20],edi
    mov [r14+24],ebp
    mov [r14+28],r12d
    mov [r14+32],r11d
    call mergeGuestFlags
    mov [r14+36],r8d
    mov [r14+560],r13d
    fxsave [r14+48]
    fxrstor [rsp+32]
    cld
    add rsp,552
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rdi
    pop rsi
    pop rbx
    ret
GmvEnter ENDP

; Entry and POPFD take a guest flag word in r8d. Keep ID and DF in
; guest state, including across scheduler exits. Only arithmetic flags
; are taken from guest data in the host POPFQ.
loadGuestFlags PROC
    mov [r14+36],r8d
    mov r10d,1
    test r8d,400h
    jz forwardStrings
    neg r10d
forwardStrings:
    mov [r14+564],r10d
    and r8d,08d5h
    or r8d,202h
    push r8
    popfq
    ret
loadGuestFlags ENDP

; Merge the arithmetic flags, IF and fixed bit 1 with the virtual ID
; and direction. The signed string step is +1 (DF=0) or -1 (DF=1).
mergeGuestFlags PROC
    and r8d,0ad7h
    mov r10d,[r14+36]
    and r10d,200000h
    or r8d,r10d
    mov r10d,[r14+564]
    and r10d,400h
    or r8d,r10d
    ret
mergeGuestFlags ENDP

readGuestFlags PROC
    pushfq
    mov r8d,[rsp]
    call mergeGuestFlags
    popfq
    ret
readGuestFlags ENDP

; Sweep-and-prune in the verified 1.0.0 image. These leaf helpers run
; inside a translated block, with 32-bit guest offsets and no host calls.
; Leave the last iteration of each slice to the normal translation: it
; also handles the exact register/flag state at a scheduler exit.
;
; 1b8e99: a lower endpoint just missed (upper[axis] < EBX). Skip more
; misses, stopping BEFORE the first crossing. The original code still
; stamps proxies and appends results in descending endpoint order.
skipClosedBounds PROC
    test esi,esi
    jz scanReturn
    lea eax,[rax+rdx*4+8]       ; last missed upper slot, known readable
    imul r8d,edi,-28
    add r8d,eax                 ; upper[axis] of proxy 0
scanNext:
    cmp r13d,1
    jbe scanDone
    cmp ecx,24
    jb scanDone
    mov r10d,[r15+rcx-20]       ; preceding bound's proxy ID
    imul r11d,r10d,28
    add r11d,r8d
    ; An upper endpoint must not dereference its ID or change EAX/EDI.
    ; Select the previous miss instead of branching on each endpoint type.
    test byte ptr [r15+rcx-24],1
    cmovnz r11d,eax
    cmovnz r10d,edi
    cmp [r15+r11],ebx
    jae scanDone
    mov eax,r11d
    mov edi,r10d
    sub ecx,12
    dec r13d
    jmp scanNext
scanDone:
    lea r8d,[rdx*4+8]
    sub eax,r8d
scanReturn:
    ret
skipClosedBounds ENDP

; Insertion and removal both repair a contiguous tail of 12-byte
; endpoints. The low bit selects lower[axis] or upper[axis] (+8).
; Each non-final iteration takes one back edge, at a different PC for
; each endpoint type. Keep both exits and the final iteration scalar.
repairBounds MACRO routine, cursor, cursor32, idx, limit
LOCAL repairNext, repairDone
routine PROC
    lea r8d,[rbp-limit]
    mov r8d,[r15+r8]
    cmp idx,r8d
    jge repairDone
    dec r8d
    lea r11d,[rdi+32]
repairNext:
    cmp idx,r8d
    jge repairDone
    cmp r13d,1
    jbe repairDone
    imul eax,dword ptr [r15+cursor],28
    add eax,[r15+r11]
    lea r10d,[cursor-4]
    mov r10d,[r15+r10]
    and r10d,1
    lea esi,[rbp-60]
    mov esi,[r15+rsi]
    lea r10d,[rsi+r10*2]
    lea r10d,[rax+r10*4]
    mov [r15+r10],idx
    inc idx
    add cursor32,12
    dec r13d
    jmp repairNext
repairDone:
    ret
routine ENDP
ENDM

repairBounds repairRemoved, rdx, edx, ecx, 44
repairBounds repairInserted, rcx, ecx, edx, 72

; Fixed read-only targets relative to r9. The translator supplies only
; constant displacements, never an address from guest data.
ALIGN 8
    dq loadGuestFlags             ; [r9-40]
    dq readGuestFlags             ; [r9-32]
    dq repairInserted             ; [r9-24]
    dq repairRemoved              ; [r9-16]
    dq skipClosedBounds           ; [r9-8]
dispatch PROC
    ; Guest loops and returns visit this path many times per draw. Preserve
    ; CF/PF/AF/ZF/SF in AH and OF in AL without a serializing POPFQ on
    ; every internal branch. The dispatcher's arithmetic leaves DF alone.
    mov r8d,eax
    lahf
    seto al
    dec r13d
    jz slowDispatch
    cmp r11d,05ef000h
    jae slowDispatch
    lea r10,GmvIndex
    mov r10d,[r10+r11*4]
    test r10d,r10d
    jz slowDispatch
    add al,7fh             ; 0+127 clears OF, 1+127 sets OF
    sahf
    mov eax,r8d
    lea r8,GmvCode
    lea r10,[r10+r8]
    jmp r10

slowDispatch:
    add al,7fh
    sahf
    mov eax,r8d
    pushfq
    test r13d,r13d
    jz finish
    cmp r11d,05ef000h
    jb finish
gate:
    cmp r11d,40001000h
    je fpResult
    cmp r11d,40001010h
    je cleanCallback
    cmp r11d,40002000h
    je copyBytes
    cmp r11d,40002080h
    je tell
    cmp r11d,40002200h
    je minDouble
    cmp r11d,40002240h
    je maxDouble
    cmp r11d,40002100h
    jb finish
    cmp r11d,400021c0h
    ja finish
    test r11d,63
    jz compareBytes
finish:
    pop r8
    ret

fpResult:
    popfq
    lea r10d,[r12-8]
    fld qword ptr [r15+r10]
    jmp guestReturn
cleanCallback:
    popfq
    add r12d,12
guestReturn:
    mov r11d,[r15+r12]
    lea r12d,[r12+4]
    jmp dispatch

; Fast imports are the same i386 cdecl leaf operations as the reference
; helpers. Synthetic PCs are never mapped as executable guest pages.
tell:
    popfq
    mov eax,[r15+r12+4]
    cmp dword ptr [r15+rax],74616467h
    jne badStream
    mov eax,[r15+rax+4]
    jmp guestReturn
badStream:
    or eax,-1
    jmp guestReturn
copyBytes:
    popfq
    mov eax,[r15+r12+4]
    mov edx,[r15+r12+8]
    mov ecx,[r15+r12+12]
    mov r8d,eax
    add r8d,ecx
    jc invalidRange
    mov r8d,edx
    add r8d,ecx
    jc invalidRange
    mov r8d,esi
    mov r10d,edi
    lea rsi,[r15+rdx]
    lea rdi,[r15+rax]
    mov edx,ecx
    cld
    rep movsb
    mov esi,r8d
    mov edi,r10d
    xor ecx,ecx
    jmp guestReturn
invalidRange:
    xor r11d,r11d
    pushfq
    jmp finish

compareBytes:
    popfq
    mov r8d,[r15+r12+4]
    mov r10d,[r15+r12+8]
    mov ecx,-1
    test r11d,40h
    jz compareReady
    mov ecx,[r15+r12+12]
compareReady:
    xor eax,eax
    test ecx,ecx
    jz guestReturn
compareLoop:
    movzx eax,byte ptr [r15+r8]
    movzx edx,byte ptr [r15+r10]
    test r11d,80h
    jz compareNow
    cmp al,65
    jb rightChar
    cmp al,90
    ja rightChar
    add al,32
rightChar:
    cmp dl,65
    jb compareNow
    cmp dl,90
    ja compareNow
    add dl,32
compareNow:
    sub eax,edx
    jne guestReturn
    test edx,edx
    jz guestReturn
    inc r8d
    inc r10d
    dec ecx
    jnz compareLoop
    jmp guestReturn

; Return one original value in ST(0), including NaNs and signed zero.
minDouble:
    popfq
    fld qword ptr [r15+r12+4]
    fld qword ptr [r15+r12+12]
    fucomip st,st(1)
    jp unordered
    ja guestReturn
    jb takeY
    test byte ptr [r15+r12+11],80h
    jnz guestReturn
    jmp takeY
maxDouble:
    popfq
    fld qword ptr [r15+r12+4]
    fld qword ptr [r15+r12+12]
    fucomip st,st(1)
    jp unordered
    jb guestReturn
    ja takeY
    test byte ptr [r15+r12+11],80h
    jz guestReturn
takeY:
    fstp st(0)
    fld qword ptr [r15+r12+12]
    jmp guestReturn
unordered:
    fucomi st,st(0)
    jnp guestReturn
    jmp takeY
dispatch ENDP
END
