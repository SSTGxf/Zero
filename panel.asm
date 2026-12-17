; Windows x64 ABI: A, B, C, K, output stride in floats, tile count, accumulate.
; Requires K divisible by four. A has six floats per K, B sixteen.
; One call walks the entire six-row panel strip, reusing the same B panel.
option casemap:none
.code

FMA_ROW macro off, lowreg, highreg, tmp
    vbroadcastss tmp, dword ptr [rcx+off]
    vfmadd231ps lowreg, tmp, ymm12
    vfmadd231ps highreg, tmp, ymm13
endm

STEP_K macro aOffset,bOffset
    vmovups ymm12, ymmword ptr [rdx+bOffset]
    vmovups ymm13, ymmword ptr [rdx+bOffset+32]
    FMA_ROW aOffset,    ymm0,  ymm1,  ymm14
    FMA_ROW aOffset+4,  ymm2,  ymm3,  ymm15
    FMA_ROW aOffset+8,  ymm4,  ymm5,  ymm14
    FMA_ROW aOffset+12, ymm6,  ymm7,  ymm15
    FMA_ROW aOffset+16, ymm8,  ymm9,  ymm14
    FMA_ROW aOffset+20, ymm10, ymm11, ymm15
endm

zero_panel proc frame
    sub rsp,168
    .allocstack 168
    vmovaps xmmword ptr [rsp+0],xmm6
    .savexmm128 xmm6,0
    vmovaps xmmword ptr [rsp+16],xmm7
    .savexmm128 xmm7,16
    vmovaps xmmword ptr [rsp+32],xmm8
    .savexmm128 xmm8,32
    vmovaps xmmword ptr [rsp+48],xmm9
    .savexmm128 xmm9,48
    vmovaps xmmword ptr [rsp+64],xmm10
    .savexmm128 xmm10,64
    vmovaps xmmword ptr [rsp+80],xmm11
    .savexmm128 xmm11,80
    vmovaps xmmword ptr [rsp+96],xmm12
    .savexmm128 xmm12,96
    vmovaps xmmword ptr [rsp+112],xmm13
    .savexmm128 xmm13,112
    vmovaps xmmword ptr [rsp+128],xmm14
    .savexmm128 xmm14,128
    vmovaps xmmword ptr [rsp+144],xmm15
    .savexmm128 xmm15,144
    .endprolog
    mov r10d,dword ptr [rsp+208]
    shl r10,2
    mov r11d,dword ptr [rsp+216]
    mov [rsp+176],rdx
    mov [rsp+184],r9d
next_tile:
    cmp byte ptr [rsp+224],0
    je clear_tile
    mov rax,r8
    vmovups ymm0,ymmword ptr [rax]
    vmovups ymm1,ymmword ptr [rax+32]
    add rax,r10
    vmovups ymm2,ymmword ptr [rax]
    vmovups ymm3,ymmword ptr [rax+32]
    add rax,r10
    vmovups ymm4,ymmword ptr [rax]
    vmovups ymm5,ymmword ptr [rax+32]
    add rax,r10
    vmovups ymm6,ymmword ptr [rax]
    vmovups ymm7,ymmword ptr [rax+32]
    add rax,r10
    vmovups ymm8,ymmword ptr [rax]
    vmovups ymm9,ymmword ptr [rax+32]
    add rax,r10
    vmovups ymm10,ymmword ptr [rax]
    vmovups ymm11,ymmword ptr [rax+32]
    add rax,r10
    jmp inner_k
clear_tile:
    vxorps ymm0,ymm0,ymm0
    vxorps ymm1,ymm1,ymm1
    vxorps ymm2,ymm2,ymm2
    vxorps ymm3,ymm3,ymm3
    vxorps ymm4,ymm4,ymm4
    vxorps ymm5,ymm5,ymm5
    vxorps ymm6,ymm6,ymm6
    vxorps ymm7,ymm7,ymm7
    vxorps ymm8,ymm8,ymm8
    vxorps ymm9,ymm9,ymm9
    vxorps ymm10,ymm10,ymm10
    vxorps ymm11,ymm11,ymm11
    align 16
inner_k:
    STEP_K 0,0
    STEP_K 24,64
    STEP_K 48,128
    STEP_K 72,192
    add rcx,96
    add rdx,256
    sub r9d,4
    jnz inner_k
    vmovups ymmword ptr [r8],ymm0
    vmovups ymmword ptr [r8+32],ymm1
    add r8,r10
    vmovups ymmword ptr [r8],ymm2
    vmovups ymmword ptr [r8+32],ymm3
    add r8,r10
    vmovups ymmword ptr [r8],ymm4
    vmovups ymmword ptr [r8+32],ymm5
    add r8,r10
    vmovups ymmword ptr [r8],ymm6
    vmovups ymmword ptr [r8+32],ymm7
    add r8,r10
    vmovups ymmword ptr [r8],ymm8
    vmovups ymmword ptr [r8+32],ymm9
    add r8,r10
    vmovups ymmword ptr [r8],ymm10
    vmovups ymmword ptr [r8+32],ymm11
    add r8,r10
    mov rdx,[rsp+176]
    mov r9d,[rsp+184]
    dec r11d
    jnz next_tile
    vmovaps xmm6,xmmword ptr [rsp+0]
    vmovaps xmm7,xmmword ptr [rsp+16]
    vmovaps xmm8,xmmword ptr [rsp+32]
    vmovaps xmm9,xmmword ptr [rsp+48]
    vmovaps xmm10,xmmword ptr [rsp+64]
    vmovaps xmm11,xmmword ptr [rsp+80]
    vmovaps xmm12,xmmword ptr [rsp+96]
    vmovaps xmm13,xmmword ptr [rsp+112]
    vmovaps xmm14,xmmword ptr [rsp+128]
    vmovaps xmm15,xmmword ptr [rsp+144]
    vzeroupper
    add rsp,168
    ret
zero_panel endp
end
