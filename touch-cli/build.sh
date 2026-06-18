#!/bin/bash
# Build touch-cli for Windows
# Requirements: MSVC (cl.exe) or MinGW (gcc)
#
# MSVC:
#   cl touch-cli.c /Fe:touch-cli.exe
#
# MinGW:
#   gcc touch-cli.c -o touch-cli.exe -luser32
echo "See comments at top of touch-cli.c for compile instructions"
