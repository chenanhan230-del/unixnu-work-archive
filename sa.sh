#!/bin/bash
# Compare the bring-up stubs against what the component archives really define.
export PATH=/usr/lib/llvm-18/bin:/usr/bin:/bin
tree=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree

echo "== archives on disk =="
ls -la $tree/build/native-keystore-events/libNativeKeyStoreEvents.a \
       $tree/build/native-legacy-display/libNativeLegacyDisplay.late.a \
       $tree/build/apple-key-store-state/NativeKeyStoreEvents.o 2>&1 | sed 's/^/  /'

echo
echo "== symbols the stubs fabricate =="
grep -o '__asm__("[^"]*")' $tree/build/bringup-stub/generated_stubs.c | sed 's/__asm__("//;s/")//' | sort > /tmp/stub_syms.txt
wc -l < /tmp/stub_syms.txt

echo
echo "== how many of them each archive defines =="
for a in $tree/build/native-keystore-events/libNativeKeyStoreEvents.a \
         $tree/build/native-legacy-display/libNativeLegacyDisplay.late.a \
         $tree/build/apple-key-store-state/NativeKeyStoreEvents.o; do
    [ -f "$a" ] || continue
    llvm-nm --defined-only "$a" 2>/dev/null | awk '{print $NF}' | sort -u > /tmp/def.txt
    hits=$(comm -12 /tmp/stub_syms.txt /tmp/def.txt | wc -l)
    echo "  $(basename $a): defines $hits of the stubbed symbols"
    comm -12 /tmp/stub_syms.txt /tmp/def.txt | head -5 | sed 's/^/      /'
done
