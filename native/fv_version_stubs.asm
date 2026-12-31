; Pure pass-through x64 jump stubs for all 17 exports of System32\version.dll.
EXTERN g_realVersionFns:QWORD
EXTERN fv_resolve_version_exports:PROC

.code

fv_slow_resolve PROC
    sub rsp, 98h
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r8
    mov [rsp+38h], r9
    mov [rsp+40h], rax
    movdqu [rsp+50h], xmm0
    movdqu [rsp+60h], xmm1
    movdqu [rsp+70h], xmm2
    movdqu [rsp+80h], xmm3
    call fv_resolve_version_exports
    mov rcx, [rsp+20h]
    mov rdx, [rsp+28h]
    mov r8,  [rsp+30h]
    mov r9,  [rsp+38h]
    mov rax, [rsp+40h]
    movdqu xmm0, [rsp+50h]
    movdqu xmm1, [rsp+60h]
    movdqu xmm2, [rsp+70h]
    movdqu xmm3, [rsp+80h]
    add rsp, 98h
    lea r10, g_realVersionFns
    mov r10, [r10 + rax*8]
    test r10, r10
    jz fail_ret
    jmp r10
fail_ret:
    xor eax, eax
    ret
fv_slow_resolve ENDP

MAKE_STUB MACRO name, idx
PUBLIC fv_stub_&name
fv_stub_&name PROC
    lea r10, g_realVersionFns
    mov r10, [r10 + idx*8]
    test r10, r10
    jz slow_&name
    jmp r10
slow_&name:
    mov eax, idx
    jmp fv_slow_resolve
fv_stub_&name ENDP
ENDM

MAKE_STUB GetFileVersionInfoA,        0
MAKE_STUB GetFileVersionInfoByHandle, 1
MAKE_STUB GetFileVersionInfoExA,      2
MAKE_STUB GetFileVersionInfoExW,      3
MAKE_STUB GetFileVersionInfoSizeA,    4
MAKE_STUB GetFileVersionInfoSizeExA,  5
MAKE_STUB GetFileVersionInfoSizeExW,  6
MAKE_STUB GetFileVersionInfoSizeW,    7
MAKE_STUB GetFileVersionInfoW,        8
MAKE_STUB VerFindFileA,               9
MAKE_STUB VerFindFileW,               10
MAKE_STUB VerInstallFileA,            11
MAKE_STUB VerInstallFileW,            12
MAKE_STUB VerLanguageNameA,           13
MAKE_STUB VerLanguageNameW,           14
MAKE_STUB VerQueryValueA,             15
MAKE_STUB VerQueryValueW,             16

END
