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

_start_paint_red:
  ret

_Start:
  /* UNIXNU_SHIM_PAINT: red before the copy, green after it, so the screen says how far the shim got. */
  mov   x7, #0x4400
  movk  x7, #0xE100, lsl #16      /* framebuffer base the loader reported: 0xE1000000 */
  mov   x8, #0x0010
  movk  x8, #0x0000, lsl #16      /* rows to paint (0x1000 rows) */
  mov   w9, #0x0000FF             /* red (ABGR/XRGB: low byte R) */
_paint_red_loop:
  str   w9, [x7], #4
  subs  x8, x8, #1
  b.ne  _paint_red_loop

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
  /* green: the firmware volume is in place and the jump is next */
  mov   x7, #0x4400
  movk  x7, #0xE100, lsl #16
  mov   x8, #0x0010
  mov   w9, #0x00FF00             /* green */
_paint_green_loop:
  str   w9, [x7], #4
  subs  x8, x8, #1
  b.ne  _paint_green_loop

  br    x5

_Dead:
  b     _Dead

.text
.align 4

_Payload:
