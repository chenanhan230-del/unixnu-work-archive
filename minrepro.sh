#!/bin/bash
C=/root/unixnu-toolchain/llvm/bin/clang
mkdir -p /tmp/bt && cd /tmp/bt || exit 1
cat > t1.cpp <<'EOF'
void *p;
int a() { return __builtin_xnu_types_compatible(__typeof__(*p), void); }
EOF
cat > t2.cpp <<'EOF'
struct S { int x; };
S *s;
int b() { return __builtin_xnu_types_compatible(__typeof__(*s), S); }
EOF
cat > t3.cpp <<'EOF'
int *i; void *v;
int c() { return __builtin_xnu_types_compatible(__typeof__(i), __typeof__(v)); }
EOF
for f in t1 t2 t3; do
  printf '%-4s ' "$f"
  out=$($C -xc++ --target=arm64-apple-ios17.0 -fsyntax-only "$f.cpp" 2>&1)
  rc=$?
  printf 'rc=%d %s\n' "$rc" "$(echo "$out" | head -1 | cut -c1-90)"
done
