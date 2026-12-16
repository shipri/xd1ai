#!/bin/sh
# builds luamind.exe (portable windows exe, x64).
# needs: python3 + pip install ziglang, and network once (lua 5.4.9 source).
set -e
cd "$(dirname "$0")"

if [ ! -d lua ]; then
  echo "fetching lua 5.4.9 source..."
  curl -sL https://codeload.github.com/lua/lua/tar.gz/refs/tags/v5.4.9 | tar xz
  mv lua-5.4.9 lua
fi

python3 gen_embeds.py > files.c

SRCS=$(ls lua/l*.c | grep -v -E '/(lua|luac)\.c$')

python3 -m ziglang cc -target x86_64-windows-gnu -O2 -s \
  -o luamind.exe main.c files.c $SRCS -I lua

echo "built:"
ls -la luamind.exe
