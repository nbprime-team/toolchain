/* libmath.c -- the smallest possible shared library.
 *
 * Two rules make a library loadable at run time on this machine (no MMU, no
 * dynamic linker):
 *
 *   1. NO RELOCATIONS.  Not one absolute address, no static data, no vtables,
 *      no function pointers.  Everything is position independent because the
 *      image can be placed at any address.
 *   2. NO OWN STATE.  Anything mutable is passed in by the caller.  That keeps
 *      the image read-only and identical for every application that uses it.
 *
 * The functions are reached by index through an offset table, never by symbol.
 */
int nbl_add(int a, int b) { return a + b; }
int nbl_mul(int a, int b) { return a * b; }

/* State is the caller's, deliberately: see rule 2. */
int nbl_bump(int *counter)
{
    if (!counter) return -1;
    *counter += 1;
    return *counter;
}

/* API version this image provides.  The host compares it before calling
 * anything: a library that loads but lies about its layout is worse than one
 * that refuses to load. */
int nbl_api_version(void) { return 1; }
