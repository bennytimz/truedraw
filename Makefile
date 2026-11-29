# TrueDraw build.
#   make test-host      build + run portable-module unit tests on the Ubuntu host (gcc)
#   make qnx            cross-build QNX 8.0 x86_64 binaries (needs: source ~/qnx800/qnxsdp-env.sh)
#   make deploy         copy QNX binaries to the running QEMU target (/data/home/root/truedraw)
#   make test-target    start plant + drivers on the target and run on-target tests
SHELL := /bin/bash

HOST_CC     ?= gcc
HOST_CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined
QCC         ?= qcc
QCFLAGS     ?= -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -O2 -g

INC      := -Ishared/ipc -Iqnx/lib
SHARED   := shared/ipc/td_ipc.c
QNXLIB   := qnx/lib/td_qnx.c

HB := build/host
QB := build/qnx

UNIT_TESTS := $(HB)/test_td_ipc
QNX_BINS   := $(QB)/plant $(QB)/scale_resmgr $(QB)/td_telemetry $(QB)/test_phase_c $(QB)/cpuprobe

.PHONY: all test-host qnx deploy test-target clean
all: test-host

# ---------- host ----------
$(HB)/test_%: tests/unit/test_%.c $(SHARED) | $(HB)
	$(HOST_CC) $(HOST_CFLAGS) $(INC) -Itests/unit -o $@ $^

test-host: $(UNIT_TESTS)
	@set -e; for t in $^; do $$t; done

# ---------- QNX ----------
qnx: $(QNX_BINS)

$(QB)/plant: qnx/plant/plant.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^
$(QB)/scale_resmgr: qnx/drivers/scale/scale_resmgr.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^ -lsecpol
$(QB)/td_telemetry: qnx/tools/td_telemetry.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^
$(QB)/cpuprobe: qnx/tools/cpuprobe.c | $(QB)
	$(QCC) $(QCFLAGS) -o $@ $^
$(QB)/test_phase_c: tests/target/test_phase_c.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^

# ---------- target (QEMU via ssh on localhost:$(SSH_PORT)) ----------
SSH_PORT ?= 2222
SSH_OPTS := -i $(HOME)/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
TGT      := root@127.0.0.1
TDIR     := /data/home/root/truedraw

deploy: qnx
	ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'mkdir -p $(TDIR)/bin $(TDIR)/log; [ -f $(TDIR)/bin/td_start.sh ] && sh $(TDIR)/bin/td_start.sh stop; true'
	scp $(SSH_OPTS) -P $(SSH_PORT) $(QNX_BINS) qnx/tools/td_start.sh $(TGT):$(TDIR)/bin/

test-target: deploy
	ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'sh $(TDIR)/bin/td_start.sh restart && $(TDIR)/bin/test_phase_c'

$(HB) $(QB):
	mkdir -p $@

clean:
	rm -rf build
