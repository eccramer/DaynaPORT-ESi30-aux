#!/bin/sh
#
# L0: verify that the driver only depends on the kernel services the mock
# layer is expected to provide.  This catches accidental new host/kernel
# dependencies before they show up as link errors in L1/L2.
#
# Usage: check_symbols.sh object-file [...]
#
set -eu

allowed="bcopy bzero printf dnaddr dncnt kmem_alloc iocheck if_attach arpresolve arpwhohas arpinput revarpinput looutput schednetisr ifa_ifwithaddr sotorawcb m_get m_freem m_copy m_pullup ipintrq etintrq ensw loif dn_test_netisr_et splimp splx in_lnaof in_broadcast __memmove_chk __memset_chk __stack_chk_fail __stack_chk_guard"

status=0

for obj in "$@"; do
    if [ ! -f "$obj" ]; then
        echo "$0: no such object: $obj" >&2
        status=1
        continue
    fi

    syms=$(nm -u "$obj" 2>/dev/null | awk '{print $NF}' | \
           sed -e 's/^_//' -e 's/@.*//' | sort -u)
    for sym in $syms; do
        # Sanitizer runtimes are injected by the compiler, not by the
        # kernel mock layer.  Ignore their symbols so the same allow-list
        # works for normal and -fsanitize=address,undefined builds.
        case "$sym" in
            __asan_*|__ubsan_*|__sanitizer_*|__tsan_*|__lsan_*) continue ;;
        esac
        case " $allowed " in
            *" $sym "*) ;;
            *)
                echo "$obj: unexpected undefined symbol: $sym" >&2
                status=1
                ;;
        esac
    done
done

exit "$status"
