# Host A/UX kernel shims

These headers let `if_dn.c` and the portable test sources build on a modern
host. They are **not** a replacement for the real A/UX headers and are never
used by the production A/UX build.

## What is real vs. shimmed

Real host headers are used where the ABI is close enough:

- `<sys/types.h>`, `<sys/errno.h>`, `<sys/socket.h>`, `<sys/param.h>`
- `<netinet/in.h>`, `<netinet/ip.h>`, `<netinet/in_systm.h>`

A/UX-specific or incompatible interfaces are shimmed:

- `sys/mbuf.h` — older `m_off`-into-`m_dat` mbuf model used by the driver
- `sys/proc.h`, `sys/protosw.h`, `sys/reg.h`, `sys/socketvar.h`,
  `sys/sysmacros.h`, `sys/user.h`
- `sys/ioctl.h` — avoids the host `<sys/sockio.h>`/`struct ifreq` conflict
- `vaxuba/ubavar.h` — `uba_device`, `uba_driver`, `args`
- `net/if.h` — `ifnet`, `ifaddr`, `ifqueue`, queue macros
- `net/netisr.h`, `net/raw_cb.h`
- `netinet/if_ether.h` — `ether_header`, Ethernet type constants
- `netinet/in_var.h`, `netinet/ip_var.h`

All shared definitions live in `aux_compat.h`; the individual headers are
thin include wrappers.

## Important limitations

- **Not a full A/UX ABI.** Structures only contain the fields the driver
  currently uses. Adding a new driver field may require extending the shim.
- **Host byte order.** The target is big-endian m68k. Tests must assert
  logical field values, not raw host-endian bytes. Big-endian verification
  belongs in L2b/L3.
- **Host pointer width.** The driver's DMA addresses are 32-bit. Avoid
  pointer-to-`unsigned int` assumptions in host tests; use a 32-bit test arena
  or run allocation tests with `-m32` when available.
- **Register access width.** `DN_READ_REG()`/`DN_WRITE_REG()` use
  `unsigned long`, which is 4 bytes on A/UX m68k but 8 bytes on a 64-bit
  host. Register-file mocks must therefore be addressed as byte arrays at
  `base + reg*4`, not as `unsigned long` arrays indexed by register number.
  A future L2 model should define the access type explicitly instead of
  relying on host `long` width.
- **No kernel locking or interrupt semantics.** `splimp()`/`splx()` are mock
  entry points. The host tests are single-threaded by design.
- **Kernel services are link-time mocks.** `if_dn.o` is expected to reference
  only the names in `l0/check_symbols.sh`. Add new names there deliberately
  when the driver starts using a new kernel service.

## L0 checks

`make -C tests/host` compiles `if_dn.c` in three configurations:

1. `-DDEBUG` only (minimum feature set)
2. production-like `-DAPPLETALK -DETHERLINK`
3. `-DDEBUG -DAPPLETALK -DETHERLINK`

It then runs the preprocessor-based descriptor layout checks and verifies the
driver's undefined-symbol allow-list.
