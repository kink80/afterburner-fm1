#!/bin/sh
# make check32: the freestanding check for 32-bit targets (the FM-1 is a 32-bit JieLi AC79).
# Usage: tools/check32.sh <clang> <build dir> <library sources...>
#
# Compiles the library with -Werror for each target below that the given clang can build for
# without a sysroot (the library includes only stdint.h and stddef.h), then checks what the
# objects need from outside: memcpy, memset and the compiler's 64-bit integer division helpers
# are allowed, nothing else (no float helper such as __aeabi_f*/__aeabi_d*/__*sf*/__*df*, no
# __mulodi4/__muloti4). Prints what the firmware must provide and the static RAM (data + bss).
# A target the clang cannot build for is skipped with a message. Run it once with JieLi's
# PI32v2 clang before integrating: tools/check32.sh <that clang> build/32 src/*.c, with its
# target added below.
set -eu
clang=$1 out=$2
shift 2

allow=" memcpy memset __divdi3 __moddi3 __udivdi3 __umoddi3 __aeabi_ldivmod __aeabi_uldivmod
 __aeabi_memcpy __aeabi_memcpy4 __aeabi_memcpy8 __aeabi_memclr __aeabi_memclr4 __aeabi_memclr8
 __aeabi_memset __aeabi_memset4 __aeabi_memset8 "
allow=$(echo $allow)   # one line, single spaces
flags="-std=c11 -Wall -Wextra -Werror -Iinclude -O2 -ffreestanding -fno-builtin -nostdlib -fno-stack-protector"

for t in armv7m-none-eabi i386-elf; do
    case $t in
    armv7m-none-eabi) tf="-mthumb -mfloat-abi=soft" ;;
    i386-elf)         tf="-mno-sse -mno-mmx -mno-80387" ;;
    esac
    if ! echo 'int x;' | "$clang" --target=$t -x c -c - -o /dev/null 2>/dev/null; then
        echo "check32: $t: $clang cannot build for it, skipped"
        continue
    fi
    d=$out/$t
    mkdir -p "$d"
    for s in "$@"; do
        "$clang" --target=$t $tf $flags -c "$s" -o "$d/$(basename "$s" .c).o"
    done
    nm -u "$d"/*.o | awk 'NF && $NF !~ /:$/ {print $NF}' | sort -u > "$d/undefined"
    nm -g --defined-only "$d"/*.o | awk 'NF == 3 {print $3}' | sort -u > "$d/defined"
    needs=$(comm -23 "$d/undefined" "$d/defined")
    bad=
    for x in $needs; do
        case " $allow " in *" $x "*) ;; *) bad="$bad $x" ;; esac
    done
    if [ -n "$bad" ]; then
        echo "check32: $t: FAILED, the library needs symbols it may not:$bad"
        exit 1
    fi
    ram=0   # sizes are hex: the shell's arithmetic reads 0x
    for h in $(nm -S "$d"/*.o | awk 'NF == 4 && $3 ~ /^[bBdD]$/ {print $2}'); do ram=$((ram + 0x$h)); done
    echo "check32: $t: ok; the firmware must provide:" $needs "; static RAM (data + bss)" "$ram" "bytes"
done
