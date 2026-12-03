; diskboot.asm - stage 1 of an installed disk, for a PC that boots by
; BIOS (TheTaaJ K134's BIOS half).
;
; An installed disk (`install`, K12) is a GPT: an EFI system partition
; with the kernels (K134), then TaajFS. UEFI firmware reads the EFI
; partition itself. A BIOS reads only the first sector - the protective
; MBR, whose code is mbr.asm's - and mbr.asm loads 2 KiB from the
; sector written at 0x1B0 to 0x7C00, as for a USB stick. On a stick that
; is the CD's stage1, which finds stage2 in ISO 9660. An installed disk
; has no ISO 9660: there it is this sector, which reads stage2 from the
; sectors right after its own 2 KiB - in the gap a GPT leaves between
; its table (sectors 2-33) and the first partition (sector 2048) - and
; starts it as stage1 would: at 0x0CC0:0000, the drive in AL.
;
; Where stage2 is, and how long: `stage2_lba` and `stage2_sectors`,
; just after the jump below, written by whoever writes the disk
; (`install`, tfstool's `gpt --bios`). 512-byte sectors.
;
; stage2 must know it came from here, not from a CD: an installed disk
; has its kernels in FAT, not ISO 9660. The 16 bytes at 0x4F0 are the
; BIOS's "inter-application communication area", left to programs:
; "TAAJDISK" and the drive go there, and stage2 reads them and wipes
; them (so that a restart from a CD does not find them).

BITS 16
ORG 0x7C00

    jmp short start
    nop
stage2_lba:     dq 0
stage2_sectors: dw 0

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    cld
    sti
    mov [drive], dl

    ; stage2 to 0x0CC0:0000, at most 64 sectors (32 KiB) per call: under
    ; the 127 many BIOSes take at most.
    mov word [dap.segment], 0x0CC0
    mov eax, [stage2_lba]
    mov [dap.lba], eax
    mov eax, [stage2_lba + 4]
    mov [dap.lba + 4], eax
    mov cx, [stage2_sectors]
    test cx, cx
    jz no_stage2
.next:
    mov ax, cx
    cmp ax, 64
    jbe .count
    mov ax, 64
.count:
    mov [dap.count], ax
    push cx
    push ax
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    pop ax
    pop cx
    jc read_failed
    sub cx, ax
    movzx eax, ax
    add [dap.lba], eax
    adc dword [dap.lba + 4], 0
    shl ax, 5                       ; sectors to 16-byte paragraphs
    add [dap.segment], ax
    test cx, cx
    jnz .next

    ; "TAAJDISK" and the drive at 0x4F0, for stage2.
    mov dword [0x4F0], 'TAAJ'
    mov dword [0x4F4], 'DISK'
    mov al, [drive]
    mov [0x4F8], al
    xor ah, ah
    jmp 0x0CC0:0x0000

no_stage2:
    mov si, msg_none
    jmp fail
read_failed:
    mov si, msg_read
fail:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    jmp fail
.halt:
    hlt
    jmp .halt

msg_none: db "TheTaaJ: no stage2 on this disk", 0
msg_read: db "TheTaaJ: the BIOS could not read stage2", 0
drive:    db 0

align 4
dap:
.size:    db 16
          db 0
.count:   dw 0
.offset:  dw 0
.segment: dw 0
.lba:     dq 0

    times 2048 - ($ - $$) db 0
