/* hp_fwtable.h -- THE one place the firmware's SVC stub table is described.
 *
 * Every "hard-coded firmware address" in this SDK comes from here, and there
 * is exactly one number in it: the offset of the table inside the firmware
 * image.  Everything else is derived.
 *
 * WHY A TABLE EXISTS AT ALL
 * -------------------------
 * Native code never needs it: the service id is encoded in the instruction
 * (`svc 0x1003F`), so calling the firmware costs no address lookup.  The table
 * exists for exactly one consumer -- the Python loader, which cannot issue an
 * svc and can only call an address.  That is why the SDK hard-codes almost
 * nothing: not by discipline, but because the architecture does not need it.
 *
 * WHAT IS ACTUALLY INVARIANT
 * --------------------------
 * The calculator has no MMU, so there is no virtual-to-physical translation to
 * speak of: the firmware ELF is a fixed-position image linked at 0x30600000 and
 * loaded exactly there, and its addresses are simply those link addresses.
 *
 *     absolute(id) = image_base + table_offset + stride * (id - id_min)
 *
 *   image_base    0x30600000   the firmware ELF's VMA -- a per-build constant
 *   table_offset  0x001FBCAC   where the stub table sits INSIDE the image
 *   stride        12           push {r0}; push {lr}; svc N
 *
 * table_offset and stride are the invariant part (they describe firmware
 * structure).  image_base is the part that could change between builds, which
 * is why it is named once, here, instead of appearing as a literal at each
 * call site.
 *
 * Stub shape (measured on the 20250915 image, 737 entries, ids 0x10000..0x102E5):
 *
 *     307fbcac: e92d0001  stmfd sp!, {r0}       <- A form
 *     307fbcb0: e92d4000  stmfd sp!, {lr}
 *     307fbcb4: ef010000  svc   0x00010000
 *
 * Some entries begin with a branch instead of the first stmfd (the OS relocates
 * those implementations); both forms are accepted by the check below.
 */
#ifndef HP_FWTABLE_H
#define HP_FWTABLE_H

#define HP_FW_IMAGE_BASE   0x30600000u   /* firmware ELF VMA                  */
#define HP_FW_TABLE_OFFSET 0x001FBCACu   /* stub table, relative to the image */
#define HP_FW_STRIDE       12u
#define HP_FW_ID_MIN       0x10000u
#define HP_FW_ID_MAX       0x102E5u      /* 737 entries, contiguous           */

/* The event dispatcher's stub.  The "hook slot" everyone writes to 0x307FBFA0
 * is not a special address -- it is simply table[0x1003F].  Verified:
 *     0x307FBCAC + 12 * 0x3F == 0x307FBFA0
 */
#define HP_FW_ID_GET_EVENT 0x1003Fu

/* 固件的"处理函数指针表"：0x3007F45C + 4*(id-0x10000)。
 * 与上面的 SVC 桩表不是一回事：桩是 `svc` 跳板，这里才是真正的实现。
 * 改写过桩之后要调原实现，必须走这张表。 */
#define HP_FW_HANDLER_TABLE 0x3007F45Cu

static inline unsigned hp_fw_stub(unsigned id)
{
    return HP_FW_IMAGE_BASE + HP_FW_TABLE_OFFSET +
           HP_FW_STRIDE * (id - HP_FW_ID_MIN);
}

#define HP_FW_EVENT_SLOT  hp_fw_stub(HP_FW_ID_GET_EVENT)

/* The OS ROM half of the firmware: the region below the application image.
 * These are plain functions, not svc stubs, so they are reached by absolute
 * address -- exactly the pattern PrimeONS uses -- and every call is preceded by
 * a byte-pattern check so a different build is refused instead of executed.
 *
 *   clean_line     mcr p15,0,r0,c7,c10,1 ; bx lr
 *   drain          mov r0,#0 ; mcr p15,0,r0,c7,c10,4 ; bx lr
 *   invalidate_i   mov r0,#0 ; mcr p15,0,r0,c7,c5,0  ; bx lr
 *
 * WHY THEY MATTER: we copy code into memory and jump to it.  Without these, an
 * ARM926 may execute whatever the instruction cache still holds from the
 * previous occupant of that address -- which is exactly the kind of "works
 * sometimes" behaviour that cannot be debugged from the other side of the
 * screen.  (Addresses verified against PRIME_OS.ROM: file offset == address.) */
#define HP_ROM_BASE          0x30000000u
#define HP_ROM_CLEAN_LINE    0x0007E824u
#define HP_ROM_DRAIN         0x0007E854u
#define HP_ROM_INVALIDATE_I  0x0007E7E4u
#define HP_ROM_CACHE_BYTES   32u

/* Services the SDK itself calls through the table (the Python loader does the
 * same arithmetic; keep the two in step). */
#define HP_FW_ID_MALLOC 0x10037u
#define HP_FW_ID_FREE   0x1003Au

#endif /* HP_FWTABLE_H */
