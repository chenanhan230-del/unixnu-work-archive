#!/bin/bash
cd /root/UniXNU || exit 1
echo "== scripts that look like firmware/prelink input preparation =="
ls scripts | grep -iE 'firmware|prelink|ipsw|policy|trust' | head -20
echo "== t733-inputs references outside package =="
grep -rn 't733-inputs' --include=*.py scripts | head -8
echo "== device package firmware-inputs: prelink/policy sections =="
grep -n 'policy\|prelink\|kernelcache\|bindings' /root/UniXNU-redwood/package/firmware-inputs.toml | head -20
