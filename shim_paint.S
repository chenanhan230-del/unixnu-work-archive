_Head:
  adr   x1, _Payload
  b     _Start

#if REQUIRES_KERNEL_HEADER == 1
_StackBase:
  .quad FD_BASE
_StackSize:
  .quad FD_SIZE
  .quad 0
  .quad 0
  .quad 0
  .quad 0
  .ascii "ARM\x64"
  .long 0
#endif

/* UNIXNU_SHIM_PAINT: fill a third of the panel red before the copy, green after it. The first version of
 * this painted only 16 KB (a few rows) and was invisible; this one paints about 3.5 MB. */
_Start:
  mov   x7, #0x4400
  movk  x7, #0xE100, lsl #16          /* framebuffer base the loader reported: 0xE1000000 */
  mov   x8, #0x0006
  movk  x8, #0x000C, lsl #16          /* 0x000C0000 32-bit words = 3 MB */
  mov   w9, #0x0000FF                 /* red */
_paint_red:
  str   w9, [x7], #4
  subs  x8, x8, #1
  b.ne  _paint_red

  mov   x4, x1
  ldr   x5, =FD_BASE
  cmp   x4, x5
  beq   _Entry
  ldr   x6,  =FD_SIZE

_CopyLoop:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  _CopyLoop
  ldr   x5, =FD_BASE

_Entry:
  mov   x7, #0x4400
  movk  x7, #0xE100, lsl #16
  mov   x8, #0x0006
  movk  x8, #0x000C, lsl #16
  mov   w9, #0x00FF00                 /* green: volume is in place, jump is next */
_paint_green:
  str   w9, [x7], #4
  subs  x8, x8, #1
  b.ne  _paint_green

  br    x5

_Dead:
  b     _Dead

.text
.align 4

_Payload:
