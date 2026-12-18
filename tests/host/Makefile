###############################################################################
# Host-side tests for the DaynaPORT E/Si30 driver.
#
# This makefile builds the production driver against the mock A/UX kernel
# surface in include/ and runs the L0 (build/static) checks.  It never
# touches real A/UX headers or hardware.
#
# Usage:
#   make -C tests/host          # build and run L0
#   make -C tests/host clean
###############################################################################

ROOT     := ../..
BUILD    := build
CC       ?= cc
CSTD     := -std=gnu89
OPT      ?= -O0 -g
WARN     ?= -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
            -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast \
            -Wno-deprecated-non-prototype -Wno-knr-promoted-parameter
# Keep bcopy/bzero as real kernel-service calls so the L0 symbol check
# sees the driver's actual mock dependencies, not libc fortified variants.
HOSTFLAGS := -fno-builtin -fno-stack-protector
CPPFLAGS += -Iinclude -I$(ROOT) -Isupport

HEADERS  := $(ROOT)/if_dn.h $(ROOT)/sonic_registers.h \
            $(wildcard include/*.h include/*/*.h)

SUPPORT  := $(BUILD)/mbuf_mock.o $(BUILD)/kernel_mock.o \
            $(BUILD)/test_util.o
L1_TESTS := $(BUILD)/test_multicast $(BUILD)/test_mbuf_copy

L2_CPPFLAGS := $(CPPFLAGS) -DDN_TEST
SIM_SUPPORT := $(BUILD)/sonic_sim.o $(BUILD)/sim_fixture.o
L2_SUPPORT  := $(SUPPORT) $(SIM_SUPPORT)
L2_TESTS    := $(BUILD)/test_init_card $(BUILD)/test_start \
               $(BUILD)/test_interrupts $(BUILD)/test_rx_path \
               $(BUILD)/test_output

.PHONY: all l0 l1 l2 test test-asan clean

all: l0 l1 l2
test: all

# Rebuild from scratch with the sanitizer runtime enabled.  A clean build
# is required because OPT affects every object, including the driver.
test-asan:
	$(MAKE) clean
	$(MAKE) OPT='-O1 -g -fsanitize=address,undefined' all

l0: $(BUILD)/test_layout \
    $(BUILD)/if_dn_min.o \
    $(BUILD)/if_dn_default.o \
    $(BUILD)/if_dn_debug.o
	@echo "== L0: descriptor layout =="
	@./$(BUILD)/test_layout
	@echo "== L0: undefined symbol allow-list =="
	@sh l0/check_symbols.sh \
		$(BUILD)/if_dn_min.o \
		$(BUILD)/if_dn_default.o \
		$(BUILD)/if_dn_debug.o
	@echo "L0 OK"

$(BUILD):
	@mkdir -p $(BUILD)

# No APPLETALK / ETHERLINK: exercises the default compile paths.
$(BUILD)/if_dn_min.o: $(ROOT)/if_dn.c $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) -DDEBUG -c $< -o $@

# Production-like defaults from the A/UX Makefile, without DEBUG.
$(BUILD)/if_dn_default.o: $(ROOT)/if_dn.c $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) \
		-DAPPLETALK -DETHERLINK -c $< -o $@

# Test/debug build: INTERNAL functions are visible for L1/L2 linkage.
$(BUILD)/if_dn_debug.o: $(ROOT)/if_dn.c $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) \
		-DDEBUG -DAPPLETALK -DETHERLINK -c $< -o $@

$(BUILD)/test_layout: l0/test_layout.c $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) $< -o $@

###############################################################################
# L1: host unit tests
#
# These link the driver built with -DDEBUG so INTERNAL functions are
# externally visible, plus the bounded mbuf mock and kernel stubs.  They
# run entirely in user space and never touch A/UX or hardware.
###############################################################################

l1: $(L1_TESTS)
	@echo "== L1: unit tests =="
	@./$(BUILD)/test_multicast
	@./$(BUILD)/test_mbuf_copy
	@echo "L1 OK"

$(BUILD)/mbuf_mock.o: support/mbuf_mock.c support/mbuf_mock.h \
		include/aux_compat.h | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/kernel_mock.o: support/kernel_mock.c include/aux_compat.h | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/test_util.o: support/test_util.c support/test_util.h | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/test_multicast: l1/test_multicast.c $(BUILD)/if_dn_debug.o \
		$(SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) \
		$< $(BUILD)/if_dn_debug.o $(SUPPORT) -o $@

$(BUILD)/test_mbuf_copy: l1/test_mbuf_copy.c $(BUILD)/if_dn_debug.o \
		$(SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(CPPFLAGS) \
		$< $(BUILD)/if_dn_debug.o $(SUPPORT) -o $@

###############################################################################
# L2: active SONIC simulator
#
# The driver is rebuilt with -DDN_TEST so every register/MAC access and
# the LCAM/RRRA poll limit route through the simulator.  Tests share a
# fixture containing a descriptor arena and an attached chip model.
###############################################################################

l2: $(L2_TESTS)
	@echo "== L2: SONIC simulation =="
	@./$(BUILD)/test_init_card
	@./$(BUILD)/test_start
	@./$(BUILD)/test_interrupts
	@./$(BUILD)/test_rx_path
	@./$(BUILD)/test_output
	@echo "L2 OK"

$(BUILD)/if_dn_test.o: $(ROOT)/if_dn.c $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		-DDEBUG -DAPPLETALK -DETHERLINK -c $< -o $@

$(BUILD)/sonic_sim.o: support/sonic_sim.c support/sonic_sim.h \
		$(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		-c $< -o $@

$(BUILD)/sim_fixture.o: support/sim_fixture.c support/sim_fixture.h \
		support/sonic_sim.h support/kernel_mock.h \
		support/mbuf_mock.h $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		-c $< -o $@

$(BUILD)/test_init_card: l2/test_init_card.c $(BUILD)/if_dn_test.o \
		$(L2_SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		$< $(BUILD)/if_dn_test.o $(L2_SUPPORT) -o $@

$(BUILD)/test_start: l2/test_start.c $(BUILD)/if_dn_test.o \
		$(L2_SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		$< $(BUILD)/if_dn_test.o $(L2_SUPPORT) -o $@

$(BUILD)/test_interrupts: l2/test_interrupts.c $(BUILD)/if_dn_test.o \
		$(L2_SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		$< $(BUILD)/if_dn_test.o $(L2_SUPPORT) -o $@

$(BUILD)/test_rx_path: l2/test_rx_path.c $(BUILD)/if_dn_test.o \
		$(L2_SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		$< $(BUILD)/if_dn_test.o $(L2_SUPPORT) -o $@

$(BUILD)/test_output: l2/test_output.c $(BUILD)/if_dn_test.o \
		$(L2_SUPPORT) $(HEADERS) | $(BUILD)
	$(CC) $(CSTD) $(OPT) $(WARN) $(HOSTFLAGS) $(L2_CPPFLAGS) \
		$< $(BUILD)/if_dn_test.o $(L2_SUPPORT) -o $@

clean:
	rm -rf $(BUILD)
