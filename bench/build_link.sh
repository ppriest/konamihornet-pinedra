#!/bin/sh
# In WSL: build/arm/link_test, and build/x86/link_test for its "model" test
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/arm build/x86; W="-std=gnu11 -Wall -Wextra -Isrc/host"
gcc -O1 -g -fsanitize=address,undefined $W -o build/x86/link_test src/host/link.c bench/link_test.c bench/core_model.c -lpthread &&
arm-linux-gnueabihf-gcc -O2 -marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static $W -o build/arm/link_test src/host/link.c bench/link_test.c bench/core_model.c -lpthread
