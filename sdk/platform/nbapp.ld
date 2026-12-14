/* nbapp.ld -- where things go inside an application image.
 *
 * The image is linked at 0 and copied to whatever address the loader got, so
 * every symbol value is an offset.  The boot record must be first because the
 * loader writes it there.  The container's entry offset is nb_start.
 */
ENTRY(nb_start)
SECTIONS
{
    . = 0;
    /* KEEP: nothing references it, so --gc-sections would drop it */
    .nbboot : { KEEP(*(.nbboot)) }
    .text   : { *(.text.start) *(.text*) }
    .rodata : { *(.rodata*) }
    /* 退出前只清 .data/.bss：.text/.rodata 是只读的，脏不了 */
    __data_start = .;
    .data   : { *(.data*) }
    .bss    : { *(.bss*) *(COMMON) }
    /* 映像的真实结尾：退出前要按这个范围把脏行 clean 掉再还给固件 */
    __image_end = .;
    /DISCARD/ : { *(.ARM.exidx*) *(.note*) *(.comment) *(.ARM.attributes) }
}
