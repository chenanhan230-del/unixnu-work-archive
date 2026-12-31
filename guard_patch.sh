#!/bin/bash
F=/root/llvm-rel-src/llvm-project/clang/lib/AST/XnuTypeSignature.cpp
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'unixnu-recursion-guard' in s:
    print('already patched'); raise SystemExit(0)
old = "  void visitRecord(const RecordDecl *RD, uint64_t BitOff, bool MostDerived) {"
new = """  // unixnu-recursion-guard: computing a record layout can ask for a type summary of a record whose
  // layout is already being built (EmptySubobjectMap -> BuildTypeTrait -> getXnuTypeSummary), which
  // recurses until the stack runs out. Skip a record that this walk is already inside.
  void visitRecord(const RecordDecl *RD, uint64_t BitOff, bool MostDerived) {
    static thread_local llvm::SmallPtrSet<const RecordDecl *, 16> visiting;
    if (const RecordDecl *def = RD ? RD->getDefinition() : nullptr) {
      if (!visiting.insert(def).second)
        return;
      visitRecordImpl(def, BitOff, MostDerived);
      visiting.erase(def);
      return;
    }
    visitRecordImpl(RD, BitOff, MostDerived);
  }

  void visitRecordImpl(const RecordDecl *RD, uint64_t BitOff, bool MostDerived) {"""
assert old in s, 'anchor missing'
s = s.replace(old, new, 1)
if '#include "llvm/ADT/SmallPtrSet.h"' not in s:
    s = s.replace('#include "clang/AST/', '#include "llvm/ADT/SmallPtrSet.h"\n#include "clang/AST/', 1)
io.open(p, 'w', encoding='utf-8').write(s)
print('patched: recursion guard + SmallPtrSet include')
PY
head -12 "$F"
