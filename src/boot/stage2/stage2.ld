ENTRY(stage2_entry) /* Entry point is the 'start' label in stage2.asm */

SECTIONS
{
    . = 0xcc00; /* Start address for the binary */
    
    /* The gaps between the objects' code (each file's .text aligned to
     * 16 or 32) are filled with this pattern, 66 90 (a two-byte NOP).
     * Without it each linker fills them its own way: GNU ld with x86
     * NOPs (66 90 ..., ending in a 90 where a gap is odd), lld with
     * int3 (CC) - so the same objects gave two stage2.bin, 105 bytes
     * apart, all in these gaps. With it, GNU ld here and ld.lld -O0 on
     * TheTaaJ (which builds its own loader, TheTaaJ selfbuild-3) write
     * the same bytes. Nothing runs in a gap: each follows a function's
     * last instruction. */
    .text : {
        *(.text)
    } =0x66906690

    .rodata : {
        *(.rodata)
    }

    .data : {
        *(.data)
    }

    .bss : {
        *(.bss)
    }

}

