/* Embeds a demo .cart in flash so a fresh console boots something playable
 * even without an SD card. The path comes from CMake (MADDECK_BUILTIN_CART). */
    .section .rodata.maddeck_builtin_cart, "a"
    .balign 4
    .global maddeck_builtin_cart
    .global maddeck_builtin_cart_end
maddeck_builtin_cart:
    .incbin MADDECK_BUILTIN_CART
maddeck_builtin_cart_end:
    .balign 4
