#!/usr/bin/env python3
"""Teach XNULOADER to hand the kernel a device tree from the payload instead of the iPhone X tree it builds."""
import io
import pathlib

PATH = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnuloader/loader.c')
source = io.open(PATH, encoding='utf-8').read()

if 'UNIXNU_PAYLOAD_DTB' in source:
    print('already patched')
    raise SystemExit(0)

# 1. the payload entry
old = """	const char *kernel_version;     /* kernel.ver: the version of the kernel in this payload (tools/kernel-version.py) */
	int usb_mode;
};"""
new = """	const char *kernel_version;     /* kernel.ver: the version of the kernel in this payload (tools/kernel-version.py) */
	const uint8_t *dtb;             /* UNIXNU_PAYLOAD_DTB: a device tree to hand over instead of the built one */
	uint32_t dtb_size;
	int usb_mode;
};"""
assert old in source
source = source.replace(old, new, 1)

# 2. recognise the entry
old = """		} else if (str_eq(e->name, "kernel.ver")) {"""
new = """		} else if (str_eq(e->name, "dtb")) {
			pi->dtb = p + sizeof(*e);            /* a real device tree for a kernel that is not the iPhone's */
			pi->dtb_size = e->size;
		} else if (str_eq(e->name, "kernel.ver")) {"""
assert old in source
source = source.replace(old, new, 1)

# 3. use it, and let boot_args and the print below see the same length
old = """	uint32_t dt_len = (uint32_t)(w.cur - w.base);
	ba->deviceTreeP = dt_pa - slide;"""
new = """	uint32_t dt_len = (uint32_t)(w.cur - w.base);
	if (pi.dtb != NULL && pi.dtb_size != 0) {
		/* UNIXNU_PAYLOAD_DTB: the payload knows which device tree its kernel needs. */
		if (pi.dtb_size > dt_max) {
			print("device tree from the payload is %x bytes, room is %x\\n",
			    (uint64_t)pi.dtb_size, dt_max);
			return 0;
		}
		memcpy((void *)dt_pa, pi.dtb, pi.dtb_size);
		dt_len = pi.dtb_size;
		print("device tree from the payload: %x bytes\\n", (uint64_t)dt_len);
	}
	ba->deviceTreeP = dt_pa - slide;"""
assert old in source
source = source.replace(old, new, 1)

io.open(PATH, 'w', encoding='utf-8').write(source)
print('loader.c: payload dtb support added')
