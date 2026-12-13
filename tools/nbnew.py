#!/usr/bin/env python3
"""nbnew -- create a new nbapp project.

    toolchain/tools/nbnew.py myapp [target-dir]

Creates target-dir/myapp/{myapp.c, Makefile}.  Then:

    cd myapp && make            ->  build/myapp.hpappdir/
    make deploy CALC=<C/DATA>   ->  copy onto the calculator

需要抗锯齿字体时不要用生成器：直接拷 `nb-freetype/demo/`（唯一被真机验证过
的模块用法），再把 `MODULES` / `EXTRA_CFLAGS` 指向 `nb-freetype`。

The generated program is a working starting point: it draws, prints, and leaves
on Esc (or by itself after a while), so a first run on hardware always tells you
something.
"""
import os
import sys

APP_C = '''/* %(name)s -- a new nbapp application.
 *
 * Everything below the line is yours.  Everything above it (entry point,
 * loader, heap, graphics and input init, metadata, main.py) is the SDK's job.
 */
#include <nbapp.h>

void nb_main(void)
{
    nb_print_clear();
    nb_print_color(0x000000);
    nb_print("%(name)s is running");
    nb_print("");
    nb_print("Esc leaves.  Nothing else to see yet.");
    nb_print("");
    nb_printf("heap reserved: %%u bytes", nb_heap_size());

    nb_print("");
    nb_print("This app exits by itself after 3 seconds.");
    nb_print("(To start from a version that reads the keyboard,");
    nb_print(" set HOOK := 1 in the Makefile and call nb_wait_esc().)");

    nb_delay(3000);         /* leave on our own: a first run must never need */
                            /* a reset, whatever the platform does with us   */
}
'''

MAKEFILE = '''# %(name)s -- build with `make`, deploy with `make deploy CALC=<C/DATA>`
#
# Everything system-level lives in the SDK; this file only says who we are.
APP   := %(name)s
HOOK  := %(flag)s
SDK   ?= %(sdk)s
include $(SDK)/templates/nbapp.mk
'''



def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    name = args[0] if args else None
    if not name:
        print(__doc__)
        return 2
    target = args[1] if len(args) > 1 else '.'
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    # make the SDK path relative to where the project will live
    d = os.path.join(target, name)
    sdk = os.path.relpath(here, os.path.abspath(d)).replace(os.sep, '/')

    if os.path.exists(os.path.join(d, name + '.c')):
        print('nbnew: %s already exists' % d)
        return 1
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, name + '.c'), 'w').write(APP_C % dict(name=name))
    open(os.path.join(d, 'Makefile'), 'w').write(
        MAKEFILE % dict(name=name, sdk=sdk, flag='0'))
    print('created %s/' % d)
    print('  next: cd %s && make' % d)
    print('        make deploy CALC=<mounted C/DATA>')
    return 0

sys.exit(main())
