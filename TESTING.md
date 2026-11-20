# Automated Test Plan — DaynaPORT E/Si30 A/UX Driver

This document proposes a layered automated test strategy for `if_dn.c`. The
goal is to get most of the value on a modern development machine with mocked
kernel/hardware interfaces, while keeping a smaller, explicitly opt-in suite
that runs on real A/UX and real hardware.

The plan is deliberately incremental: the first phase can be built without
changing the production driver, and later phases add only small, compile-time
test seams.

---

## 1. Goals and non-goals

### Goals

1. Catch regressions in the packet path, descriptor management, SONIC
   register programming, and ioctl behaviour without requiring a Macintosh.
2. Run the same portable unit/simulation tests under both a modern compiler
   and the A/UX `gcc 2.7.2` toolchain.
3. Provide a safe, non-destructive A/UX hardware self-test tier that uses the
   existing `dnprobe` sandbox ring.
4. Provide a separate, opt-in hardware-in-the-loop (HIL) tier for real
   network traffic on the SE/30.
5. Make memory-leak, buffer-overrun, wild-pointer, and "stuck transmit"
   regressions reproducible.
6. Keep the default test command fast, deterministic, and off-hardware.

### Non-goals

- Testing the SONIC silicon itself (timing, analogue 10BASE-T behaviour,
  collision handling) in software. The mock models register/descriptor
  semantics only.
- Automatically rebooting or reflashing the fragile A/UX machine on every
  pull request. HIL tests are serialized and manually promoted.
- Reproducing the exact A/UX kernel scheduler or interrupt latency. Tests
  call the driver functions directly.

---

## 2. Constraints that shape the design

| Constraint | Consequence |
|---|---|
| Driver is kernel code using A/UX `ifnet`/`mbuf`/`uba_driver` APIs | Host tests need a mock A/UX kernel surface, not the real headers. |
| K&R-style C, old `gcc 2.7.2` on A/UX | Portable tests must stay C89: no `//`, no `stdint.h`, no variadic macros, no `long long`. |
| m68k is big-endian; CI hosts are little-endian | Tests must assert logical field values, not raw host-endian bytes. Add a big-endian check (A/UX or qemu-m68k). |
| `unsigned int` is 32-bit and is used for DMA addresses | Run host tests with `-m32` where possible; avoid truncating host pointers in allocation tests. |
| DMA addresses must be physical and 64 KB aligned | The mock DMA allocator must model both the low identity-mapped and high `.bss` mapping cases. |
| Real A/UX crashes require a long fsck | Default tests never touch hardware. HIL tests are explicit, serialized, and have a recovery path. |
| Existing `dnprobe` already has a private sandbox ring | Reuse it for hardware register/DMA tests instead of inventing a kernel test module. |

---

## 3. Test layers

| Layer | Where | What it proves | Runs per PR? |
|---|---|---|---|
| **L0 — Build/static** | CI | Driver and tests compile; descriptor constants are self-consistent; no unexpected undefined symbols. | Yes |
| **L1 — Host unit** | macOS/Linux | Pure logic: mbuf copying, hash, multicast refcounts, output/ioctl/probe logic with stubs. | Yes |
| **L2 — Host SONIC simulation** | macOS/Linux | Register/DMA programming, init sequence, TX/RX descriptor state machines, interrupt handling. | Yes |
| **L2b — Big-endian cross-check** | Linux + qemu-m68k (optional) | Descriptor/CAM byte layout and 32-bit address arithmetic under m68k-like ABI. | Optional/nightly |
| **L3 — A/UX user-space suite** | Real A/UX box | Same L1/L2 tests through the real old compiler and big-endian CPU, without loading a kernel module. | Nightly/manual |
| **L4 — A/UX hardware self-test** | Real SE/30 + card | `dnprobe` register/ROM/init/loopback tests against the actual SONIC. | Manual/nightly |
| **L5 — A/UX HIL** | Real SE/30 + card + peer | Install/reboot, ARP/ICMP/TCP, long RX/TX runs, down/up, uninstall. | Manual/nightly |

The important split is **L1–L3 are software-only** and safe. **L4–L5 touch the
card or kernel** and are never part of the default test target.

---

## 4. Test harness architecture

### 4.1 Directory layout

```text
tests/
  README.md
  host/
    Makefile
    include/                 # A/UX kernel API shims
      aux_compat.h           # structures, macros, constants
      sys/{types,errno,ioctl,mbuf,param,proc,protosw,reg,socket,
           socketvar,sysmacros,user}.h
      vaxuba/ubavar.h
      net/{if,netisr,raw_cb}.h
      netinet/{if_ether,in,in_systm,in_var,ip,ip_var}.h
    support/
      mbuf_mock.h/.c         # bounded allocator, leak/fault injection
      ifnet_mock.h/.c        # ifnet/ifaddr/queues, packet capture
      sonic_sim.h/.c         # register + DMA state machine
      frame_builder.h/.c     # Ethernet frame helpers
      test_util.h/.c         # ASSERT, fork-per-test, alarm timeout
      phys_mock.h/.c         # fake phys() for dnprobe tests
    unit/
      test_multicast.c
      test_mbuf_copy.c
      test_descriptors.c
      test_output.c
      test_ren_output.c
      test_ioctl.c
      test_probe_attach.c
      test_tx_pump.c
    sim/
      test_init_card.c
      test_dma_alloc.c
      test_start.c
      test_interrupts.c
      test_rx_path.c
      test_ring_invariants.c
      test_regressions.c
    fuzz/
      fuzz_rx_copy.c
      fuzz_tx_copy.c
      fuzz_machine.c
    corpus/
  portable/                 # same L1/L2 sources, A/UX build wrapper
    Makefile
  aux/
    hw-selftest.sh          # L4: dnprobe, non-destructive
    hil.sh                  # L5: installed driver network tests
    console.py              # serial automation / panic detection
    tcp_echo_client.c       # small BSD-socket client for A/UX
    README.md
  tools/
    hash_reference.py       # independent multicast-hash oracle
    parse_dnprobe.py        # turn dnprobe output into assertions
```

L0, L1 and the active L2 SONIC simulation are implemented today: run
`make -C tests/host` (see `tests/README.md` and
`tests/host/include/README.md`).  L1 covers the multicast hash and multicast
enable, plus TX/RX mbuf copying.  L2 covers `dn_init_card()`, `dn_start()`,
`dnint()`, `dn_rpkt()`, descriptor rings and `ren_output()` using a shared
simulator/fixture in `tests/host/support/`.  The suite is also runnable under
ASan/UBSan with `make -C tests/host test-asan`.

### 4.2 Mock A/UX kernel surface

`if_dn.c` uses a relatively small set of kernel services. The shim should
provide only those, with test instrumentation:

- **mbufs**: `struct mbuf`, `MGET`, `m_get`, `m_copy`, `m_pullup`,
  `m_freem`, `mtod`, `M_DONTWAIT`, `MT_DATA`, `MT_HEADER`, `M_COPYALL`,
  `MLEN`, `MMINOFF`, `MMAXOFF`.
  - Backed by a fixed pool so leaks and double frees are detected.
  - Counters: live allocations, total allocations, high-water mark.
  - Fault injection: fail the Nth allocation, return short buffers, or return
    an mbuf with no room for the Ethernet header.
- **ifnet / ifaddr / queues**: `struct ifnet`, `struct ifaddr`,
  `struct arpcom`, `struct ifqueue`, `IF_ENQUEUE`, `IF_DEQUEUE`, `IF_QFULL`,
  `IF_DROP`, `ifa_ifwithaddr`, `IA_SIN`.
  - Queues are real linked lists so the driver's queue code is exercised.
  - Packet capture: every enqueued/dequeued frame is recorded for assertions.
- **network/ARP hooks**: `arpresolve`, `arpwhohas`, `arpinput`,
  `revarpinput`, `looutput`, `schednetisr`, `ipintrq`, `etintrq`.
  - Default stubs do nothing.
  - Tests can script return values and inspect whether the mbuf was consumed.
- **interrupt masking**: `splimp`, `splx` as counters/no-ops.
- **allocation**: `kmem_alloc` replaced by a mock that returns a 64 KB-aligned
  block from a controlled 32-bit arena, and records the requested size.
- **probe**: `iocheck` returns 0/1 as scripted.
- **glue**: `bcopy`, `bzero`, `printf`, `af`, `ethertype`, `ioctl`
  constants, `struct uba_device`, `struct uba_driver`, `struct args`,
  `struct socket`, `struct rawcb`, `sotorawcb`.

The shim is intentionally boring: it is not a reimplementation of A/UX, just
enough ABI to compile and run the driver functions.

### 4.3 Mock SONIC model

The SONIC is modelled as a 64-entry register file plus a descriptor/buffer
arena. It supports two modes:

1. **Passive register model** — reads/writes behave like memory; commands are
   completed manually by the test (`sim_complete_lcam()`, etc.). Used for
   testing register programming order and timeout handling.
2. **Active state machine** — `CR_RST`, `CR_RXEN`, `CR_RXDIS`, `CR_TXP`,
   `CR_LCAM`, `CR_RRRA`, `CR_STR`, and `CR_STP` change state; the model reads
   descriptors, transfers frames, sets TDA/RDA status, and raises ISR bits.
   Used for end-to-end TX/RX/interrupt tests.

The active model should mimic these behaviours, because they are exactly the
ones the driver depends on:

- Writes to `DCR`/`DCR2` only take effect while `CR_RST` is set.
- `CR_RST` clears the chip state; clearing `RST` exits reset.
- `LCAM` reads the CDA at `(URRA << 16) | CDP` and copies CAM entries.
- `RRRA` reads RRA entries at `(URRA << 16) | RRP` and updates
  `CRBA0/1`, `RBWC0/1`, `RRP`.
- `TXP` reads the TDA at `(UTDA << 16) | CTDA`, DMAs the fragment from
  `TXBUF`, writes `TCR_PTX`/`TCR_EXC`/`TCR_FU` into the TDA status, and sets
  `ISR_TXDN`.
- Receive: test code injects a frame into a receive buffer and fills an RDA
  with status/len/pkt_ptr/seq/in-use, then sets `ISR_PKTRX`.
- `ISR` is write-to-clear for the bits written with 1.
- `RWP`/`RRP`/`RSA`/`REA`/`EOBC` are ordinary registers with the driver's
  expected low-halfword behaviour.

### 4.4 Test seams (small, production-safe)

The production build must be unchanged. Proposed additions, all guarded by
`#ifdef DN_TEST`:

1. **Register access** in `if_dn.h`:

   ```c
   #ifdef DN_TEST
   unsigned short dn_test_read_reg(void *base, int reg);
   void dn_test_write_reg(void *base, int reg, unsigned short val);
   #define DN_READ_REG(base, reg)  dn_test_read_reg((base), (reg))
   #define DN_WRITE_REG(base, reg, val) \
       dn_test_write_reg((base), (reg), (val))
   #endif
   ```

   This lets the simulator intercept command writes and trigger DMA, instead
   of only inspecting memory after the call.

2. **Slot base** in `if_dn.h`:

   ```c
   #ifdef DN_TEST
   unsigned char *dn_test_slot_base(int slot);
   #define DN_SLOT_BASE(slot) dn_test_slot_base(slot)
   #endif
   ```

   The production macro computes `0xF0000000 + (slot << 24)`, which is not
   mappable on a modern host.

3. **DMA allocator** in `if_dn.c`: route `kmem_alloc()` and the
   physical-address calculation through a test hook, or compile the
   allocation-path tests only with a 32-bit host model. The hook should
   return both a virtual pointer and a physical address so the low-heap and
   `.bss` cases can be tested.

4. **Poll limits** in `if_dn.c`: the `1000000`-iteration LCAM/RRRA loops are
   fine on real hardware but slow in unit tests. Under `DN_TEST`, make the
   limit a variable or a macro (`DN_TEST_POLL_LIMIT`) so timeout tests are
   fast.

5. **Static diagnostics**: move `dn_badlen_printed` and `dn_wild_printed`
   from file-scope statics into `struct dn_softc`, or add a
   `dn_test_reset_state()` helper. Otherwise output and "print at most four
   times" behaviour leaks between tests.

6. **Internal visibility**: either compile the test build with `-DDEBUG`
   (existing `INTERNAL` becomes empty) or add `DN_TEST` to the same
   condition. Prefer explicit `DN_TEST` so tests do not accidentally depend
   on debug-only behaviour.

7. **Prototype cleanup**: add `dn_tx_pump()` to `if_dn.h` so tests can call
   it directly without an ad-hoc declaration.

8. **Dead code removed**: `dn_bit_reverse_byte()` was dropped.  It existed to
   support other Dayna cards, but this driver only matches board ID 0x890.

### 4.5 Test runner

- One executable per suite (`test_unit`, `test_sim`), or a single runner with
  suite selection.
- Each test runs in a forked child with `alarm(N)`:
  - Host: catches segfault/ASan abort/infinite loop without killing the run.
  - A/UX: catches the same without taking down the shell.
- Parent reports TAP-like output and a summary.
- Options: `--no-fork` for debugger use, `--filter PATTERN`, `--seed N`.
- On exit, assert the mock mbuf pool is balanced and no queue contains an
  unexpected frame.

### 4.6 Portable/A/UX build

Keep the L1/L2 sources C89-clean and free of host-only features. The same
sources are built two ways:

- **Host**: `clang`/`gcc`, `-std=gnu89`, `-Wall -Wextra`, optional
  `-m32`, ASan/UBSan.
- **A/UX**: `/usr/local/Gnu/gcc` (2.7.2), `-DDEBUG -DDN_TEST`, no
  sanitizers, linked against A/UX libc only.

On A/UX, the portable suite is uploaded with `tools/xfer.py` and run as a
normal user-space binary. It does **not** call `phys()` or touch the card.

---

## 5. Detailed test matrix

The IDs below are suggestions for test names. "Mock" means the L1/L2 harness.

### 5.1 Pure utilities

| ID | Test | Expected |
|---|---|---|
| `multicast_hash_vectors` | Hash the golden vectors in Appendix A. | Exact bucket values match. |
| `multicast_hash_range` | Hash 10,000 random 6-byte addresses. | Result always `0..63`; deterministic across runs. |
| `multicast_hash_collision` | Feed two addresses known to share a bucket. | Same result; used by refcount tests. |
| `descriptor_constants` | Compile-time/static assertions on all offsets and sizes. | No overlaps; `DN_DESC_SIZE < 0x10000`; CDA ends before the 64 KB limit. |
| `descriptor_doc_consistency` | Compare `if_dn.h` sizes with `sonic_registers.h` comments/constants. | Flags the current `SIZEOF_SONIC_TD_32BIT 64` vs `DN_TD_SIZE 32` mismatch. |

### 5.2 TX-side mbuf copying

| ID | Test | Expected |
|---|---|---|
| `tx_copy_single` | One mbuf with a 14-byte header + payload. | Returns total bytes; buffer contains exact bytes. |
| `tx_copy_chain` | 3-mbuf chain. | Concatenated in order; length is sum. |
| `tx_copy_empty_mbuf` | Chain contains a zero-length mbuf. | Skipped, not counted. |
| `tx_copy_truncate` | Chain total 2000 bytes. | Returns the largest whole-mbuf prefix that does not exceed `ETHERMTU + 14` (1514); no partial mbuf copied. |
| `tx_copy_oversize_first` | First mbuf alone is 2000 bytes. | Returns 0 and copies nothing. |
| `tx_copy_no_mbuf` | `m == NULL`. | Returns 0; no crash. |

### 5.3 RX-side copying and validation

Setup: a mock softc with a 64 KB-aligned descriptor arena; an RDA at
`rx_next`; a receive buffer inside the arena.

| ID | Test | Expected |
|---|---|---|
| `rx_copy_valid` | 1518-byte SONIC length (includes FCS), valid pointer. | Returns chain; 1514 bytes after FCS strip; header + payload correct. |
| `rx_copy_min_valid` | Length 18. | Accepted; 14 bytes after strip. |
| `rx_copy_too_short` | Length 17. | `NULL`; no mbuf allocated. |
| `rx_copy_too_long` | Length 1523. | `NULL`; no mbuf allocated. |
| `rx_copy_no_prx` | RDA status without `RCR_PRX`. | `NULL`; no allocation. |
| `rx_copy_ptr_before` | `pkt_ptr < desc_base_phys`. | `NULL`; no read outside arena. |
| `rx_copy_ptr_at_end` | `pkt_ptr == base + DN_DESC_SIZE` for nonzero len. | `NULL`. |
| `rx_copy_ptr_exact_end` | `pkt_ptr - base == DN_DESC_SIZE - len`. | Accepted (boundary). |
| `rx_copy_multi_mbuf` | Payload larger than `MLEN`. | Multiple mbufs; concatenation matches buffer. |
| `rx_copy_alloc_fail_top` | Fail first `MGET`. | `NULL`; allocator balance restored. |
| `rx_copy_alloc_fail_mid` | Fail second/third `MGET`. | Partial chain freed; balance restored. |
| `rx_copy_no_sonic` | `sc->sonic == NULL` and wild pointer. | No diagnostic register reads; `NULL`. |

### 5.4 Descriptor rings and `dn_rpkt`

| ID | Test | Expected |
|---|---|---|
| `ring_layout_initial` | Run `dn_init_card` against the passive model. | TDA status 0/link EOL; RDA circular links, in-use; RRA pointers/sizes; CDA entry pointers 0..15; only CAM entry 0 enabled. |
| `ring_one_eol` | Process frames across several ring wraps. | Exactly one RDA EOL at all times; EOL moves behind the read pointer. Also force the `eol_rx == rx_entry` branch and decide whether it is reachable in normal operation; today that branch clears the old EOL without re-adding one. |
| `ring_rda_recycle` | Process one frame at `rx_next`. | Old RDA status cleared, in-use set, link to next; `rx_next` advances. |
| `ring_rwp_advance` | Process one frame. | RWP advances exactly one RRA entry modulo `DN_NUM_RRS`. |
| `ring_rwp_wrap` | Set RWP to the last entry before processing. | Wraps to the base, not an out-of-range entry. |
| `rpkt_ip` | RDA contains `ETHERTYPE_IP`. | `if_ipackets++`, `NETISR_IP` scheduled, `ipintrq` gets one mbuf with `ifnet *` prepended. |
| `rpkt_arp` | `ETHERTYPE_ARP`. | `arpinput` called once; no IP queue entry. |
| `rpkt_revarp` | `ETHERTYPE_REVARP`. | `revarpinput` called once. |
| `rpkt_appletalk` | Type <= `ETHERMTU`, `NETISR_ET` set. | `m_pullup` called; AppleTalk queue gets frame. |
| `rpkt_unknown` | Unsupported ethertype. | mbuf freed; no queue entry. |
| `rpkt_copy_fail` | `dn_rx_copy` returns NULL. | RDA still recycled; no leak. |
| `rpkt_queue_full` | `ipintrq` full. | Frame dropped, queue drop counter incremented, mbuf freed. |

### 5.5 `dn_output()` and `ren_output()`

| ID | Test | Expected |
|---|---|---|
| `output_down` | `IFF_UP` or `IFF_RUNNING` missing. | `ENETDOWN`; mbuf freed. |
| `output_unsupported_family` | `AF_UNKNOWN`. | `EAFNOSUPPORT`; mbuf freed. |
| `output_ip_unresolved` | `arpresolve` returns 0. | Returns 0; mbuf is not freed (ARP owns/holds it). |
| `output_ip_resolved` | `arpresolve` returns 1. | `ETHERTYPE_IP`; header dhost from ARP; shost from `dn_addr`; enqueued; `dn_start` called. |
| `output_broadcast_copy` | Broadcast or `INADDR_ANY`. | `m_copy` called; `looutput` called with the copy. |
| `output_unspec` | `AF_UNSPEC` with a full Ethernet header in `sa_data`. | Header used; enqueued. |
| `output_etherlink` | `AF_ETHERLINK`. | Header taken from mbuf; enqueued. |
| `output_appletalk_valid` | Type 0..`ETHERMTU`. | Header taken from mbuf; enqueued. |
| `output_appletalk_invalid` | Type > `ETHERMTU`. | `EINVAL`; mbuf freed. |
| `output_prepend_header` | `m_off` too small; `m_get` succeeds. | New header mbuf prepended; chain intact; old head freed exactly once. |
| `output_prepend_alloc_fail` | `m_get` fails. | `ENOBUFS`; original chain freed; `mcopy` freed. |
| `output_queue_full` | `IF_QFULL` true. | `ENOBUFS`; drop counter incremented; chain freed. |
| `output_loopback_result` | `looutput` returns an error. | Error propagated. |
| `ren_output_null_rp` | `sotorawcb` returns NULL. | `ENOPROTOOPT`; mbuf freed. |
| `ren_output_wrong_family` | non-`AF_ETHERLINK`. | `EPROTOTYPE`; mbuf freed. |
| `ren_output_no_laddr` | `RAW_LADDR` clear. | `EADDRNOTAVAIL`; mbuf freed. |
| `ren_output_zero_addr` | `sin_addr == 0`. | `EADDRNOTAVAIL`; no `ifa_ifwithaddr` call, no `if_output` call, mbuf freed. |
| `ren_output_addr_unavailable` | nonzero addr, `ifa_ifwithaddr` returns 0. | `EADDRNOTAVAIL`; mbuf freed. |
| `ren_output_dispatch` | valid ifa. | Calls `ifp->if_output(ifp, m, &rp->rcb_laddr)`. |

### 5.6 `dn_tx_pump()` and start

| ID | Test | Expected |
|---|---|---|
| `pump_inactive` | `tx_active == 0`. | Returns 0; no queue action. |
| `pump_pending` | active, TDA status 0. | Returns 0; stays active. |
| `pump_success` | active, TDA status `TCR_PTX`. | `if_opackets++`; `tx_active = 0`; returns 1. |
| `pump_error` | status `TCR_EXC` or `TCR_FU`. | `if_oerrors++`; `tx_active = 0`. |
| `pump_restart` | completion + queued packet. | `dn_start` consumes next packet. |
| `pump_self_heal` | TXDN + RX burst in same interrupt. | TX reaped by the safety-net pump; no permanently stuck `tx_active`. |
| `start_inactive_queue` | empty `if_snd`. | No descriptor change; no TXP. |
| `start_while_active` | `tx_active == 1`. | Returns without dequeueing. |
| `start_single_fragment` | one mbuf. | TDA fields: status 0, config 0, pkt_size, frag_count 1, frag ptr, frag size, EOL link. |
| `start_min_frame` | 20-byte frame. | TDA pkt_size/frag_size 60. |
| `start_min_frame_padding` | Reuse the TX buffer with a long frame, then send a 20-byte frame. | The 40 pad bytes transmitted after the frame are deterministic/zero, not stale bytes from the previous frame. **Expected to fail until fixed**; this is a security regression test. |
| `start_ring_rotate` | several starts. | `tx_next` advances modulo `DN_NUM_TDS`; each TDA gets EOL. |
| `start_ctda_low_half` | high physical address. | Only low 16 bits written to CTDA; UTDA supplies upper half. |
| `start_txp` | valid queue. | `CR_TXP` written exactly once. |

### 5.7 `dnint()` interrupts

| ID | Test | Expected |
|---|---|---|
| `int_no_unit` | `dn_units[slot]` explicitly set to -1. | Returns safely; no register access. |
| `int_bad_slot` | `args->a_dev` outside `dn_units[]`. | Returns safely (add bounds check if needed). |
| `int_no_base` | `base`/`sonic` NULL. | Returns safely. |
| `int_txdn` | `ISR_TXDN`. | `dn_tx_pump` called. |
| `int_pktrx_burst` | 8 pending RDAs. | All 8 processed; loop bounded at `DN_NUM_RDS`. |
| `int_pktrx_stale` | no RDA with `RCR_PRX`. | No packets processed. |
| `int_rba` | `ISR_RBA`. | `if_ierrors++`; RRP reset to RRA base; `CR_RRRA` issued. |
| `int_rde` / `int_rbe` | respective bits. | `if_ierrors++`. |
| `int_isr_clear` | unknown/masked ISR bits. | Writes only `isr & ISR_ALL_INTS`; write-to-clear semantics. |
| `int_safety_pump` | ISR without TXDN but finished TX. | TX still reaped. |
| `int_zero_isr` | ISR reads 0. | Still calls pump; no ISR write. |

### 5.8 `dn_probe`, `dn_attach`, `dn_reset`, `dn_init`

| ID | Test | Expected |
|---|---|---|
| `probe_no_cards` | `ui_unit >= dncnt`. | Returns 0. |
| `probe_too_many` | `ui_unit >= N_DN`. | Returns 0. |
| `probe_iocheck_fail` | `iocheck` returns 0. | Returns 0; base NULL. |
| `probe_wrong_rev` | SR != `0x0100/0x0101`. | Returns 0; base NULL; no reset writes. |
| `probe_rev_0100` / `probe_rev_0101` | valid SR. | Returns 1; `sonic = base + 0x800`; reset sequence `CR_RST` then 0; `dn_units[slot]` set. |
| `probe_slot_base` | slot values 9/A/B/E. | Correct `0xF...0000` base (host: test hook). |
| `attach_fields` | `dn_attach`. | `if_unit/name/mtu/init/ioctl/output/reset/flags` set; `if_attach` called; `ensw[0].pr_output == ren_output`; mcast refcounts zero. |
| `reset_dead` | `dn_info[unit] == NULL` or not alive. | Returns 0; no re-init. |
| `reset_live` | valid unit. | Clears `IFF_RUNNING`; calls `dn_init`. |
| `init_no_addr` | `if_addrlist == NULL`. | Returns -1; no allocation. |
| `init_low_heap` | allocator returns low VA where `phys == va`, 64 KB aligned. | Ring at block base; desc_base/phys set; returns 0. |
| `init_bss_heap` | allocator returns VA >= `0x12000000`. | Ring at aligned base + `0xB000`; `phys = va - 0x12000000 + 0x45000`; 64 KB aligned. |
| `init_unaligned_base` | allocator returns a misaligned base. | Ring is rounded up; still fits slack. |
| `init_slack_arithmetic` | Property-check the allocator layout constants. | `0xB000 + DN_DESC_SIZE < DN_ALLOC_SLACK`; both ring placements fit inside the requested block. |
| `init_map_check_fail` | identity write-back check fails. | Fails cleanly; interface down; no use of bad block. |
| `init_reuse` | second `dn_init` with existing `desc_base`. | No second allocation; descriptor area zeroed; card re-initialized. |
| `init_queue_drain` | queue already has packets. | `dn_start` called after init. |

### 5.9 `dn_init_card()` register programming

Use the passive simulator and assert the exact sequence/value, not just final
state.

| ID | Test | Expected |
|---|---|---|
| `initcard_reset_first` | entry. | `CR_RST` written before any DCR/DCR2 write. |
| `initcard_dcr` | DCR write. | `DCR_EXBUS | DCR_DW32 | DCR_BMS | DCR_RFT1 | DCR_TFT0`; DCR2 = 0. |
| `initcard_exit_reset` | `CR_CR`. | `RST` cleared, no other command bits. |
| `initcard_tda` | TDA init. | Status 0; link `0x0001` for all entries. |
| `initcard_rda` | RDA init. | In-use 1; links to next; EOL only on last. |
| `initcard_rra` | RRA init. | Buffer pointers into `DN_RB_OFFSET`; size `DN_RBSIZE`; no overlap with CDA. |
| `initcard_upper_regs` | UTDA/CTDA/URDA/CRDA/URRA/RSA/REA/RRP/RWP. | Upper halves from ring phys; low halves correct; RWP = `RRA + (N-1)*RR_SIZE`; RWP != RRP. |
| `initcard_eobc` | EOBC. | `DN_RBSIZE - 2`. |
| `initcard_cda_entries` | CDA. | Entry pointer words = 0..15; CAM enable only after entry 0. |
| `initcard_cda_mac` | MAC in CDA. | CAP0/1/2 octet swap exactly as `addr1<<8|addr0`, etc. |
| `initcard_lcam_before_rrra` | command order. | LCAM completes before RRRA. |
| `initcard_lcam_timeout` | simulate LCAM never clearing. | Bounded poll; prints TIMEOUT; function returns. |
| `initcard_rrra_timeout` | simulate RRRA never clearing. | Bounded poll; prints TIMEOUT; function returns. |
| `initcard_rcr_brd` | RCR. | `RCR_BRD`; **not** `0x0300`/MAC loopback. |
| `initcard_tcr` | TCR. | 0. |
| `initcard_imr` | IMR. | `PKTRXEN | TXDNEN | RDEEN | RBEEN | RBAEN`. |
| `initcard_isr_clear` | ISR. | Writes `ISR_ALL_INTS`. |
| `initcard_rxen_str` | final CR. | `CR_RXEN | CR_STR`. |
| `initcard_state_reset` | softc. | `tx_next/tx_active/rx_next/rr_next = 0`; `eol_rx = DN_NUM_RDS - 1`. |

### 5.10 `dn_ioctl()` and multicast

| ID | Test | Expected |
|---|---|---|
| `ioctl_sifaddr_inet` | `SIOCSIFADDR`, AF_INET. | `IFF_UP` set; `dn_init`; `ac_ipaddr` set; `arpwhohas` called. |
| `ioctl_sifaddr_noninet` | AF_UNSPEC. | `EINVAL`; no init. |
| `ioctl_sifflags_up` | not running, `IFF_UP`. | `dn_init` called. |
| `ioctl_sifflags_down` | running -> down. | `IFF_RUNNING` cleared; **only `CR_RXDIS` written**, no RRRA/LCAM; `IFF_NOTRAILERS` enforced. |
| `ioctl_sifflags_down_twice` | already down. | No crash; no spurious commands. |
| `ioctl_smar` | `SIOCSMAR` with an address. | Refcount bucket incremented; `RCR_AMC` set. |
| `ioctl_sumar` | `SIOCUMAR` after add. | Refcount decremented; `RCR_AMC` cleared when bucket reaches 0. |
| `ioctl_sumar_underflow` | remove without add. | Refcount stays 0; `RCR_AMC` not set. |
| `ioctl_multicast_collision` | two addresses in the same bucket. | Add twice -> 2; one remove -> still AMC; second remove -> clear. |
| `ioctl_unknown` | unknown command. | `EINVAL`. |

### 5.11 `dnprobe` helper tests (host)

`dnprobe.c` already has `LOCAL_PHYS_STUB`, which makes it testable without a
real `phys()`. Add a fake `phys()` that maps a synthetic 16 MB slot image and
compile the file with `main` renamed.

| ID | Test | Expected |
|---|---|---|
| `probe_sr_values` | `sr_is_sonic` for 0x0100/0x0101/0x0004/0x0006/others. | Correct classification. |
| `probe_bit_reverse` | all 256 bytes. | Matches table. |
| `probe_rom_sanity` | synthetic declaration ROM with 0x5A/0xFF and byte-lane. | Parser finds header and board ID. |
| `probe_rom_eolist` | directory with `0xFF` terminator. | Stops at EOLIST. |
| `probe_rom_bad_offset` | directory offset out of range. | Falls back without overread. |
| `probe_mac_candidates` | raw vs bit-reversed Dayna OUI at `+0xFFE004`. | Both identified; no false positive. |
| `probe_desc_dump` | synthetic TDA/RDA/RRA. | Printed fields match expected values. |
| `probe_rinit_state` | synthetic chip that completes LCAM/RRRA. | CRBA/RBWC/RRP/RWP match ring. |

These are valuable because `dnprobe` is the main hardware diagnostic tool; a
bug in it can send the debugging effort in the wrong direction.

---

## 6. Regression suite for known defects

Each entry is a named test so the fix cannot silently regress.  All four
defects found while building the host suites are now fixed in `if_dn.c` and
covered by ordinary assertions; reintroducing any one of them fails the
default `make -C tests/host` run.  The regression tests are
`test_short_frame_padding` / `test_short_frame_after_long_frame`,
`test_zero_addr` / `test_zero_addr_after_dispatch`, `test_unset_slot` /
`test_out_of_range_slot`, and `test_rx_eol_same_entry`.

| Historical issue | Regression test |
|---|---|
| `dn_output` mbuf leak on error paths | `output_*` tests assert allocator balance on every error path. |
| Uninitialized `error` after `IF_QFULL` | `output_queue_full` expects `ENOBUFS`. |
| TX stuck because TXDN was swallowed | `int_safety_pump`, `pump_self_heal`. |
| Down path re-asserted RRRA/LCAM | `ioctl_sifflags_down` asserts only `CR_RXDIS`. |
| RX stopped after exactly 8 packets (EOL left on wrap) | `ring_one_eol`, plus HIL 100-packet receive test. |
| RX length includes FCS | `rx_copy_valid`/`rx_copy_too_long` boundary tests. |
| Wild `pkt_ptr` caused a bus error | `rx_copy_ptr_*` tests; host ASan proves no OOB read. |
| RCR init selected MAC loopback | `initcard_rcr_brd`. |
| CR bits in the wrong halfword | `initcard_*` command tests assert exact low-half values. |
| DCR written outside reset | `initcard_reset_first`; passive model ignores DCR outside reset. |
| LCAM before URRA / wrong CDA page | `initcard_lcam_before_rrra`, `initcard_upper_regs`. |
| RWP == RRP stalls RX | `initcard_upper_regs` asserts RWP is one behind RRP. |
| 32-bit descriptor field indexing | `descriptor_constants`, `ring_layout_initial`, plus big-endian L2b. |
| CAM octet order | `initcard_cda_mac`. |
| 64 KB ring alignment / VA-to-PA mapping | `init_*` tests. |
| Probe accepted wrong silicon | `probe_wrong_rev`. |
| Short-frame padding leaks stale TX bytes | `test_short_frame_padding`, `test_short_frame_after_long_frame` (fixed). |
| `ren_output` uninitialized `ifa` when address is zero | `test_zero_addr`, `test_zero_addr_after_dispatch` (fixed). |
| `dnint()` accepts an unconfigured/out-of-range NuBus slot | `test_unset_slot`, `test_out_of_range_slot` (fixed). |
| `dn_rpkt()` drops the ring's only EOL when consuming that entry | `test_rx_eol_same_entry` (fixed). |

### Historical defects found while writing this plan

All five items below were identified during test development. Items 1, 2, 4
and 5 were reproduced by failing tests and then fixed in the driver; item 3
remains a documentation mismatch reported by the L0 layout check:

1. `dn_start()` raised a short frame's length to 60 without zeroing the
   remainder of `DN_TXBUF_OFFSET`. It now clears the padding tail.
2. `ren_output()` left `ifa` uninitialized when the raw socket's local address
   was `0`, then dereferenced it. It now rejects a zero address before any
   lookup and before touching `ifa`.
3. `sonic_registers.h` documents/defines 32-bit TDA/RDA/RRA sizes that do not
   match the `DN_TD_SIZE`/`DN_RD_SIZE`/`DN_RR_SIZE` values actually used by
   `if_dn.h`. The L0 layout check prints a non-fatal note about this.
4. `dnint()` indexed `dn_units[args->a_dev]` without validating the slot, so an
   unset entry aliased unit 0. It now range-checks the slot and requires the
   device's own slot to match before servicing the interrupt.
5. The `eol_rx == rx_entry` branch in `dn_rpkt()` cleared the old EOL without
   re-adding one. The link rewrite now preserves EOL on the recycled entry.

---

## 7. A/UX test tiers

### 7.1 L3 — portable user-space suite on A/UX

Purpose: prove the L1/L2 suite also builds and passes with the real compiler,
real libc, and big-endian CPU.

Steps:

1. Build the portable test binary with
   `make -C tests/portable CC=/usr/local/Gnu/gcc`.
2. Upload with `python3 tools/xfer.py tests/portable/dntest /root/dntest`.
3. Run `./dntest` as a normal user.
4. Capture output and exit status over the serial console or a login shell.

Do not run `dn_init` allocation tests that depend on the real kernel
allocator; those are L2-only or require the kernel. Everything else (mbuf
copying, hashing, descriptor logic, register simulation, output/ioctl with
mocks) can run in user space.

This tier is especially important for:

- K&R C compatibility with `gcc 2.7.2`.
- Big-endian interpretation of descriptor fields and CAM words.
- 32-bit `unsigned int`/pointer arithmetic.
- A/UX `mbuf`/`ifnet` field-name assumptions in the shim.

### 7.2 L4 — non-destructive hardware self-test

These tests touch the real card but do not install a kernel or enable receive
DMA. They should run with the `dn` interface down.

`tests/aux/hw-selftest.sh --slot 9`:

| Step | Command | Assertion |
|---|---|---|
| Card/register file present | `dnprobe -regs 9` | Contains `SR:SONIC`; DCR/RCR/CR readback sane. |
| Register snapshot | `dnprobe -cap 9` | No unexpected fatal ISR bits; RRP/RWP/RSA/REA coherent. |
| Init without RX | `dnprobe -rinit 9` | `RRRA_done=YES`; CRBA/RBWC match the sandbox ring; `CR_RXEN` not set. |
| Loopback TX/RX | `dnprobe -rxlb 9` | TXP clears; RDA[0] has `RCR_PRX`; length/pointer plausible; no fault. |
| Descriptor view | `dnprobe -desc 9` | RDA in-use/link and RRA buffer pointers match the sandbox ring. |
| Optional | `dnprobe -mac 9` | Reports candidate/full-window OUI hits; informational only. |

Rules:

- Require an explicit `--slot` and `AUX_HW=1`.
- Refuse to run if `ifconfig dn0` shows `UP` or `RUNNING`.
- Never run `dnprobe -wr`, `-find`, or `-rsweep` automatically; those are
  manual debugging tools.
- Run each probe in a child process (as `dnprobe` already does) and treat a
  signal as a failure, not a machine crash.
- Capture the full output as a CI artifact.

### 7.3 L5 — hardware-in-the-loop network tests

Prerequisites: a known-good kernel backup (`/unix.good`), the driver installed,
a peer host on the same LAN, and serial console access.

`tests/aux/console.py` should provide:

- send command / wait for prompt;
- capture output with timeout;
- detect panic strings (`panic`, `Kernel bus error`, `trap`, `Unexpected`);
- optionally restore `/unix.good` and reboot on panic;
- run commands via the existing tmux/screen or pyserial path.

`tests/aux/hil.sh --peer <ip> --slot 9`:

1. **Boot/probe**
   - Reboot the box.
   - Assert console shows successful `dnN` probe/attach and no panic.
   - Assert `ifconfig dn0` reports `UP,BROADCAST,NOTRAILERS,RUNNING`.
2. **Identity**
   - Assert `dn0` has a valid unicast MAC (not all-zero/all-FF, not multicast).
   - If using the burned-in MAC, assert the Dayna OUI `00:80:19` when known.
3. **ICMP**
   - Peer sends/receives N pings; or run A/UX `ping <peer>` unbounded and
     interrupt it, parsing the statistics summary (A/UX `ping` has no count
     flag).
   - Assert 0% loss for N=10, then N=100.
   - Assert `netstat -i` shows `Ipkts`/`Opkts` increasing, `Oerrs=0`.
   - Include a full-size payload (1472-byte ICMP payload) to exercise a
     1518-byte frame and the FCS-strip path.
4. **Long RX / EOL-chase regression**
   - Send at least 100 frames in a burst.
   - Assert all are received; this catches the old "stops at 8" stall.
5. **TX under RX load**
   - Send a burst of outbound traffic while inbound traffic is active.
   - Assert every outbound packet is accounted for and `tx_active` does not
     remain stuck (indirectly: no silent TX stalls, `Opkts` advances).
6. **TCP**
   - Run `tests/aux/tcp_echo_client` on A/UX against a peer echo server.
   - Send a known payload; assert byte-for-byte echo.
7. **Down/up**
   - `ifconfig dn0 down`; assert `RUNNING` clears and `dnprobe -regs` shows
     receiver disabled, with no RRRA/LCAM side effects.
   - `ifconfig dn0 up`; repeat a short ping test.
8. **Uninstall/reinstall**
   - `make unconf`, reboot (optional), assert no `dn0` and no panic.
   - Reinstall with `make install && make autoconfig && newunix dn`, reboot,
     repeat the short smoke test.

Because the machine is fragile, L5 should be:

- serialized (one job at a time),
- run only on a self-hosted runner,
- triggered manually or nightly, never on untrusted PRs,
- time-limited, with automatic console capture and recovery,
- allowed to fail the job without leaving the machine booted from a bad
  kernel (restore `/unix.good` on panic).

---

## 8. CI plan

### 8.1 Pull-request workflow

`.github/workflows/tests.yml` on `ubuntu-latest` and `macos-latest`:

1. Build the host unit and simulation suites with:
   - `clang` and `gcc`,
   - `-std=gnu89 -Wall -Wextra`,
   - `-O1 -g`,
   - `-fsanitize=address,undefined` where supported.
2. Run all L1/L2 tests.
3. Run short fuzz smoke tests (e.g. 30 seconds each) with libFuzzer on Linux.
4. On `ubuntu-latest`, repeat the build with `-m32` to match the driver's
   32-bit address arithmetic, if `gcc-multilib` is available.
5. Optional: cross-compile the portable suite for `m68k-linux-gnu` and run it
   under `qemu-m68k` for big-endian coverage.
6. Publish logs and coverage summary.

### 8.2 A/UX workflows

- `aux-portable.yml` (nightly/manual): upload and run the portable suite on
  A/UX over serial; store output.
- `aux-hil.yml` (manual/nightly): self-hosted runner with labels
  `self-hosted, aux, se30`; `concurrency: aux-hil`; environment approval;
  run L4 then L5; artifacts include console log, `dnprobe` output,
  `ifconfig`, `netstat -i`, and a pass/fail summary.
- Do not expose the serial device or credentials to fork PRs.

### 8.3 Suggested make targets

Top-level Makefile is A/UX-specific; keep host tests in `tests/host`.

```sh
# Modern OS
make -C tests/host test          # L1 + L2
make -C tests/host test-asan     # ASan/UBSan
make -C tests/host fuzz-smoke    # short fuzz run
make -C tests/host coverage      # gcov/llvm-cov report

# A/UX, user space
make -C tests/portable test CC=/usr/local/Gnu/gcc

# A/UX, hardware (explicit opt-in)
AUX_HW=1 tests/aux/hw-selftest.sh --slot 9

# A/UX, full HIL (manual/nightly only)
AUX_HIL=1 tests/aux/hil.sh --peer 192.168.1.11 --slot 9
```

The default `make test` at the repository root should remain a no-op or a
clear "host tests are under tests/host" message on A/UX, so nobody accidentally
starts a hardware test.

---

## 9. Fuzzing and property tests

### 9.1 `dn_rx_copy` fuzzer

Input: a serialized fake softc (`desc_base_phys`, `desc_base`, `sonic`) plus
RDA status/length/pointer/seq values and buffer contents.

Assertions:

- no read outside the descriptor arena (ASan),
- length returned is always <= 1514,
- no mbuf leak on reject paths,
- pointer guard never allows `pkt_ptr` outside the arena.

### 9.2 `dn_tx_copy` fuzzer

Input: a random mbuf chain (lengths, offsets, next pointers), and a random
buffer size.

Assertions:

- never writes past the 1514-byte limit,
- return value is bounded,
- every copied byte matches the source concatenation,
- no crash on zero-length/oversized chains.

### 9.3 Machine/state fuzzer

Generate random sequences of:

- TX completions (PTX/EXC/FU),
- RX frames (IP/ARP/AppleTalk/unknown, valid/invalid lengths),
- ISR bits (TXDN/PKTRX/RBA/RDE/RBE),
- ioctls (up/down/multicast add/remove).

After each step assert invariants:

- `tx_next`, `rx_next`, `rr_next` in range;
- `eol_rx` in range;
- exactly one RDA EOL;
- `tx_active` is 0 or 1 and a completed TX is never stuck forever;
- RWP/RRP relationship is one of the legal states;
- mbuf pool balanced at the end;
- no queue pointer cycles.

This is the highest-value fuzz target for the driver's state machine.

### 9.4 Hash property test

Compare `dn_multicast_hash` against an independent implementation in Python
(Appendix A) for random addresses, and against the real card's hash via
`dnprobe` if a register for the bucket is observable.

---

## 10. Coverage and success criteria

- **L1/L2 line coverage**: 85%+ of `if_dn.c` excluding `#ifdef`-disabled
  diagnostics; 100% of the pure helper functions.
- **Branch coverage**: every error path in `dn_output`, `dn_ioctl`,
  `dn_rx_copy`, `dn_tx_copy`, `dn_probe`, and `dn_init`.
- **Fault injection**: every `MGET`/`m_get`/`m_copy` failure path leaves the
  mbuf pool balanced.
- **Known regressions**: every row in section 6 has at least one test.
- **A/UX portable suite**: passes on `gcc 2.7.2`.
- **A/UX L4**: `dnprobe -rinit` and `-rxlb` pass consistently.
- **A/UX L5**: 100-packet ICMP run, TCP echo, down/up, and reinstall pass
  without panic; `Oerrs=0`, no stuck TX.
- **Fuzz**: no crashes/OOB/leaks in a 10-minute nightly run per target.

---

## 11. Phased implementation

### Phase 0 — Foundation (fastest path to value)

- Create `tests/host/include` shims and `aux_compat.h`. *(done)*
- Add the mock mbuf pool, ifnet/queue, and test runner. *(mbuf pool and
  assertion helpers done; ifnet/queue capture pending)*
- Add `DN_TEST` seams for register access, slot base, MAC PROM reads and poll
  limits. *(done)*
- Implement L1 tests for hash, mbuf copy, descriptors, output, ioctl,
  probe/attach/reset, tx pump. *(hash, multicast enable, mbuf copy and
  `ren_output` done; the rest pending)*
- Add CI workflow for L1 and the build.
- **Exit:** `make -C tests/host test` passes on Linux and macOS.

### Phase 1 — SONIC simulation

- Implement `sonic_sim` (active model). *(done)*
- Add `dn_init_card`, `dn_start`, `dnint`, `dn_rpkt`, ring-invariant tests. *(done)*
- Add the known-regression suite. *(four defects fixed and covered by normal
  assertions; remaining L1/L2 output/ioctl cases pending)*
- Add fault injection and mbuf-balance assertions. *(done in support mocks)*
- **Exit:** L2 suite passes; all section 6 regressions covered.

### Phase 2 — A/UX portability + L4

- Build the same portable suite with A/UX `gcc 2.7.2`.
- Add `tests/aux/hw-selftest.sh` and `parse_dnprobe.py`.
- Add `phys_mock` and host tests for `dnprobe` helpers.
- **Exit:** portable suite and L4 pass on the real SE/30.

### Phase 3 — HIL automation

- Add `tests/aux/console.py`, `hil.sh`, `tcp_echo_client.c`.
- Add boot/reboot/panic detection and `/unix.good` recovery.
- Add the 100-packet, full-size-frame, TX-under-RX, down/up, and reinstall
  tests.
- **Exit:** nightly HIL run is stable enough to be useful.

### Phase 4 — Hardening

- Add libFuzzer targets and the state-machine fuzzer.
- Add `-m32` and optional qemu-m68k big-endian coverage.
- Add coverage reporting and a flaky-test quarantine policy.
- **Exit:** coverage targets met; fuzz runs clean nightly.

---

## 12. Risks and mitigations

| Risk | Mitigation |
|---|---|
| Shim subtly differs from A/UX ABI | Run the same tests on A/UX in L3; keep the shim minimal and documented. |
| Host is little-endian, driver targets m68k | Assert logical values; add L3 and optional qemu-m68k. |
| `unsigned int`/pointer casts truncate on 64-bit hosts | Use `-m32` for allocation/address tests; use a 32-bit test arena. |
| Mock SONIC is too permissive | Model datasheet rules (DCR only in reset, command completion, write-to-clear ISR) and test that invalid sequences are rejected/ignored. |
| HIL tests crash the machine | Never in PR CI; serialized; console capture; `/unix.good` recovery; explicit env gate. |
| Tests depend on print output | Assert counters/state first; only use output parsing for `dnprobe` scripts. |
| Static "print first 4" counters leak between tests | Move them into softc or reset them in the harness. |
| Fuzzers find real bugs but the driver is fixed only in production | Prefer fix-first; otherwise mark the test `expected-fail` with a tracking issue. |

---

## Appendix A — Golden multicast hash vectors

Independent implementation of the driver's algorithm
(`crc = 0xFFFFFFFF`, LSB-first bytes, polynomial `0x04C11DB7`, result
`(crc >> 23) & 0x3F`):

| MAC | Bucket |
|---|---:|
| `01:00:5e:00:00:01` | 63 (`0x3F`) |
| `33:33:00:00:00:01` | 51 (`0x33`) |
| `ff:ff:ff:ff:ff:ff` | 62 (`0x3E`) |
| `00:80:19:0b:4a:3c` | 24 (`0x18`) |
| `02:00:00:00:00:09` | 31 (`0x1F`) |
| `01:00:5e:7f:ff:fa` | 28 (`0x1C`) |
| `33:33:ff:00:00:01` | 45 (`0x2D`) |

`tests/tools/hash_reference.py` should contain the same algorithm and be used
to generate more vectors, so the C test and the oracle are independently
written.

## Appendix B — Descriptor layout invariants

From `if_dn.h`:

```text
TDA   0x0000 + 4*32  = 0x0080
RDA   0x0080 + 8*28  = 0x0160
RRA   0x0160 + 8*16  = 0x01E0
TXBUF 0x01E0 + 2048  = 0x09E0
RB    0x09E0 + 8*2048 = 0x49E0
CDA   0x49E0 + 260   = 0x4AE4
```

Assertions:

- each region starts exactly where the previous ends;
- `DN_DESC_SIZE == 0x4AE4` and is `< 0x10000`;
- the receive buffers do not overlap the CDA;
- `DN_CDA_CAMEN_OFF == 0x4AE0`;
- `DN_ALLOC_SLACK` is large enough for both ring placements
  (`0xB000 + 0x4AE4 < 0x20000`).

## Appendix C — Suggested first tests to write

If only a small initial change is desired, implement these first:

1. `multicast_hash_vectors` — pure, no mocks beyond the shim.
2. `tx_copy_chain` and `tx_copy_truncate`.
3. `rx_copy_valid`, `rx_copy_too_short`, `rx_copy_too_long`,
   `rx_copy_ptr_before`, `rx_copy_ptr_at_end`.
4. `output_down`, `output_unsupported_family`, `output_queue_full`,
   `output_prepend_alloc_fail`.
5. `ioctl_sifflags_down` (assert only `CR_RXDIS`).
6. `pump_self_heal`.
7. `ring_one_eol` and `ring_rwp_advance`.
8. `initcard_rcr_brd`, `initcard_upper_regs`, `initcard_reset_first`.
9. `probe_wrong_rev`, `probe_rev_0101`.
10. `start_min_frame_padding` and `ren_output_zero_addr` (expected to expose
    two current defects).

These ten areas cover the highest-risk logic and most of the historical bug
list without requiring the SONIC active model yet.
