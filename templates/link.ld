/* Linked at 0: every symbol value IS its offset from the load address, which
 * is what lets the stub add one base and get exact function addresses. */
ENTRY(nbl_init)
SECTIONS {
    . = 0;
    /* entry0 must be the very first bytes: its address IS the image base */
    /* the boot record is written by the loader at offset 0 */
    .nblboot : { *(.nblboot) }
    .text : { *(.text.entry0) *(.text.entry1) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.ARM.exidx*) *(.note*) *(.comment) }
}
