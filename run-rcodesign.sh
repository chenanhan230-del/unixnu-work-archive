#!/bin/bash
export HOME=/root
export PATH=/root/.cargo/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
cd /root
/root/.cargo/bin/cargo install apple-codesign --locked 2>&1
echo "EXIT=$?"
