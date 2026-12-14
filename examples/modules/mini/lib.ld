/* Everything at address 0: the image is position independent by construction,
 * so its link address is only a reference point for the offset table. */
ENTRY(nbl_add)
SECTIONS
{
    . = 0;
    .text : { *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    .bss  : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
