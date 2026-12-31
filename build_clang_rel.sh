#!/bin/bash
# Rebuild clang for the pinned llvm-project with assertions off, using -j6 so the host stays usable.
set -u
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
COMMIT=58c46bae21181fb4240cf964461bea738d96d50e
SRC=/root/llvm-rel-src
PREFIX=/root/llvm-rel
JOBS=${JOBS:-6}
mkdir -p "$SRC"
cd "$SRC" || exit 1
if [ ! -d llvm-project ]; then
  echo "== download llvm-project@$COMMIT =="
  for i in 1 2 3; do
    curl -fL --retry 2 --connect-timeout 20 -o "$SRC/llvm.tar.gz" \
      "https://codeload.github.com/llvm/llvm-project/tar.gz/$COMMIT" && break
    sleep 10
  done
  mkdir -p tmp && tar xzf "$SRC/llvm.tar.gz" -C tmp && mv tmp/llvm-project-* llvm-project && rm -rf tmp llvm.tar.gz
fi
cd llvm-project || exit 1
if [ ! -f .patched ]; then
  git init -q . 2>/dev/null || true
  git apply /root/UniXNU/scripts/linux/llvm-xnu-builtin-type.patch && touch .patched && echo "patch applied"
fi
echo "== configure (assertions off, -j$JOBS) =="
cmake -G Ninja -S llvm -B build \
  -DLLVM_ENABLE_PROJECTS=clang -DLLVM_TARGETS_TO_BUILD=AArch64 \
  -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_ASSERTIONS=OFF \
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
  -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_ENABLE_ARCMT=OFF -DLLVM_PARALLEL_LINK_JOBS=1 \
  -DCMAKE_C_COMPILER=/usr/lib/llvm-18/bin/clang -DCMAKE_CXX_COMPILER=/usr/lib/llvm-18/bin/clang++ \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" >> /tmp/llvm-rel.log 2>&1
echo "== build =="
ninja -C build -j"$JOBS" install-clang install-clang-resource-headers >> /tmp/llvm-rel.log 2>&1
rc=$?
echo "ninja exit=$rc"
if [ $rc -eq 0 ] && [ -x "$PREFIX/bin/clang" ]; then
  echo "RELEASE_CLANG_OK $($PREFIX/bin/clang --version | head -1)"
fi
