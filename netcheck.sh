#!/bin/bash
echo "env tokens:"
env | grep -iE 'GITHUB_TOKEN|GH_TOKEN' || echo "(none)"
echo "rate_limit code:"
curl -s -o /tmp/rl.json -w "%{http_code}\n" -H "User-Agent: t" https://api.github.com/rate_limit
head -c 400 /tmp/rl.json; echo
echo "raw.githubusercontent code:"
curl -s -o /dev/null -w "%{http_code}\n" https://raw.githubusercontent.com/apple-oss-distributions/xnu/xnu-10063.121.3/iokit/DriverKit/IOUserClient.h
echo "codeload code (HEAD):"
curl -s -o /dev/null -w "%{http_code}\n" -I https://codeload.github.com/apple-oss-distributions/xnu/tar.gz/xnu-10063.121.3
echo "proxy env:"
env | grep -iE 'proxy'
