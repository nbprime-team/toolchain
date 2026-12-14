/* module.ld -- link a loaded module at address 0.
 *
 * Address 0 is not where it runs.  It is the reference point the entry offsets
 * and the relocation table are expressed against: "entry 3 is 0x1a4 bytes into
 * the image", "the word at 0x300 must have the load base added to it".  Both
 * are load-address independent, which is the property that lets one file serve
 * every application that opens it.
 *
 * .bss is last, so the packed image is exactly [0, end of .data) and the zeroed
 * window that follows it is a separate range the loader is told about.
 */
SECTIONS
{
    . = 0;
    .text    : { *(.text.start) *(.text*) }
    .rodata  : { *(.rodata*) }
    .data    : { *(.data*) }
    . = ALIGN(8);
    .bss     : { *(.bss*) *(COMMON) }
    /* libgcc 的展开器（即使不用异常也可能被拉进来）会引用这两个符号。
     * 模块没有 .ARM.exidx（上面被丢弃），所以它们指向 0 是准确的。 */
    __exidx_start = 0;
    __exidx_end = 0;
    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
        *(.note*)
        *(.ARM.attributes)
    }
}
