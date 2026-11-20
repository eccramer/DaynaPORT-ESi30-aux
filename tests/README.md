# Tests

See `../TESTING.md` for the full layered plan.

## Current status

Implemented on the host:

- **L0 — build/static checks**: descriptor layout, undefined-symbol
  allow-list, three driver compile configurations.
- **L1 — unit tests**: multicast hash and enable, TX/RX mbuf copying,
  bounded mbuf pool with leak and fault injection.
- **L2 — active SONIC simulator**: register/DMA programming, init sequence,
  CAM load, TX/RX descriptor state machines, interrupt handling and output
  paths.

```sh
make -C tests/host          # build and run L0 + L1 + L2
make -C tests/host l0       # build/static checks only
make -C tests/host l1       # L1 unit tests only
make -C tests/host l2       # L2 SONIC simulation only
make -C tests/host test-asan # clean rebuild with ASan/UBSan
```

Nothing in these targets touches A/UX headers or hardware. The default
`make` never loads a kernel module or touches the card.

### L2 simulator

`host/support/sonic_sim.c` models a 64-entry SONIC register file plus a
descriptor/buffer arena. The driver is rebuilt with `-DDN_TEST`, which routes
`DN_READ_REG`, `DN_WRITE_REG`, `DN_READ_MAC`, `DN_SLOT_BASE` and the command
poll limits through the simulator without changing production behaviour.
The model implements:

- reset/DCR gating, write-to-clear ISR, command completion and fault
  injection (stuck LCAM/RRRA, forced TX status);
- CAM descriptor loading, RRRA buffer reload, TXP descriptor walks with
  frame capture, and RX frame injection with FCS and status updates;
- an event trace used to assert command ordering.

`host/l2/` contains five suites:

| Suite | Coverage |
|---|---|
| `test_init_card` | ring layout, register values, CAM, command order, probe, timeout handling |
| `test_start` | TX descriptor programming, multi-packet queue, ring wrap, short-frame padding |
| `test_interrupts` | ISR demux, RX burst, error counters, write-to-clear, safety-net TX pump, slot validation |
| `test_rx_path` | RDA release/re-link, EOL movement (including consuming the EOL entry), RWP wrap, length/pointer validation |
| `test_output` | `ren_output` error paths, dispatch and zero-address rejection |

### Fixed defects / regression coverage

Four defects found while developing the simulator are fixed in `if_dn.c`.
Each is now covered by ordinary assertions, so reintroducing the bug fails
the default test run:

| Defect | Fix | Regression test |
|---|---|---|
| Stale TX buffer tail used as short-frame padding | `dn_start()` zeroes the bytes between the frame and 60 | `test_short_frame_padding`, `test_short_frame_after_long_frame` |
| `dnint()` serviced an unconfigured slot as unit 0 | Range-check `a_dev` and require `sc->slot == a_dev` | `test_unset_slot`, `test_out_of_range_slot` |
| `dn_rpkt()` lost EOL when consuming the EOL descriptor | Preserve the EOL bit in the link rewrite | `test_rx_eol_same_entry` |
| `ren_output()` dereferenced uninitialised `ifa` for a zero address | Reject zero addresses before lookup and initialise `ifa` | `test_zero_addr`, `test_zero_addr_after_dispatch` |

There are no expected failures (XFAILs) in the host suites. The assertion
helpers still support XFAIL blocks for future work.

## Layout

```text
host/
  include/       A/UX kernel API shims (host only)
  support/       mbuf mock, kernel mock, SONIC simulator, fixture, assertions
  l0/            compile-time/static checks
  l1/            host unit tests
  l2/            host SONIC simulation tests
  build/         generated objects and test binaries (ignored)
```

## Adding driver dependencies

If the driver starts calling a new kernel service, L0 will fail with
`unexpected undefined symbol`. Add the name to the allow-list in
`host/l0/check_symbols.sh` and implement the mock for L1/L2 as needed.

Sanitizer runtime symbols (`__asan_*`, `__ubsan_*`, etc.) are ignored by that
check so the same allow-list works for normal and sanitizer builds.

## Portability

The `support/`, `l1/` and `l2/` sources are C89-clean so the A/UX `gcc 2.7.2`
build can reuse them later. They use the shim types and `bcopy()` rather than
host-only interfaces. The host build uses `-std=gnu89` for the production
driver, which is K&R-style.

The suites use only shim types and the C library; there are no host POSIX
dependencies in the portable sources.
