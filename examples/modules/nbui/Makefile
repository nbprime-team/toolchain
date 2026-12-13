# nbui.nbl -- a small widget library, itself a loaded module, on top of nb-freetype.
#
# NO FreeType HERE.  nbui draws rectangles and asks the host table for text, so
# it is a few kilobytes rather than a second copy of a rasteriser.  That is the
# point of the layering: two dependents share one engine.

MODULE  := nbui
ENTRIES := nbui_version nbui_init nbui_begin nbui_panel nbui_label \
           nbui_button nbui_rule nbui_field nbui_end
SRCS    := nbui.c

include ../../../templates/module.mk
