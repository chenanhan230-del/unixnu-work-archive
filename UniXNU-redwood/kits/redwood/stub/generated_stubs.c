/* generated bring-up stubs: one empty definition per unresolved kernel symbol */
#include <stdint.h>
#include <stddef.h>
uint64_t stub_0(void) __asm__("__ZN16IOAESAccelerator12_queueLockedEP23IOAESAcceleratorCommand");
uint64_t stub_0(void) { return 0; }

uint64_t stub_1(void) __asm__("__ZN16IOAESAccelerator13_startCommandEv");
uint64_t stub_1(void) { return 0; }

uint64_t stub_2(void) __asm__("__ZN16IOAESAccelerator17createSpecialKeysEv");
uint64_t stub_2(void) { return 0; }

uint64_t stub_3(void) __asm__("__ZN16IOAESAccelerator17performAESQuantumEP23IOAESAcceleratorCommand");
uint64_t stub_3(void) { return 0; }

uint64_t stub_4(void) __asm__("__ZN16IOAESAccelerator18completeAESQuantumEP23IOAESAcceleratorCommand");
uint64_t stub_4(void) { return 0; }

uint64_t stub_5(void) __asm__("__ZN16IOAESAccelerator18disableHardwareKeyEj");
uint64_t stub_5(void) { return 0; }

uint64_t stub_6(void) __asm__("__ZN16IOAESAccelerator19performImmediateAESEP23IOAESAcceleratorCommand");
uint64_t stub_6(void) { return 0; }

/* A C++ complete-object constructor must return `this` in x0.
 * NativeAES::MetaClass::alloc() calls this ctor and then stores the vtable through
 * the returned pointer, so a 0 return is a write to NULL (far=0, esr=0x96000045). */
uint64_t stub_7(uint64_t self) __asm__("__ZN16IOAESAcceleratorC2EPK11OSMetaClass");
uint64_t stub_7(uint64_t self) { return self; }

uint64_t stub_8(void) __asm__("__ZN16IOAESAcceleratorD2Ev");
uint64_t stub_8(void) { return 0; }

uint64_t stub_12(void) __asm__("__ZN16IOAESAccelerator12_completeAESEP23IOAESAcceleratorCommand");
uint64_t stub_12(void) { return 0; }

uint64_t stub_13(void) __asm__("__GLOBAL__sub_I_NativeKeyStoreEvents.cpp");
uint64_t stub_13(void) { return 0; }

uint64_t stub_14(void) __asm__("__GLOBAL__sub_I_NativeLegacyDisplay.cpp");
uint64_t stub_14(void) { return 0; }
