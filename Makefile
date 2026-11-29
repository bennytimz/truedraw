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

INC      := -Ishared/ipc -Iqnx/lib -Icore
SHARED   := shared/ipc/td_ipc.c
HDRS     := $(wildcard core/*.h shared/ipc/*.h qnx/lib/*.h tests/unit/*.h)
CORE     := core/td_order.c core/td_druglib.c core/td_rules.c core/td_sm.c core/td_interlock.c
QNXLIB   := qnx/lib/td_qnx.c qnx/lib/td_server.c

HB := build/host
QB := build/qnx

UNIT_TESTS := $(HB)/test_td_ipc $(HB)/test_rules $(HB)/test_sm $(HB)/test_interlock
QNX_BINS   := $(QB)/plant $(QB)/scale_resmgr $(QB)/td_telemetry $(QB)/test_phase_c $(QB)/cpuprobe \
              $(QB)/arm_resmgr $(QB)/interlock $(QB)/rules $(QB)/controller $(QB)/tdctl $(QB)/test_phase_d \
              $(QB)/gateway $(QB)/test_phase_e

.PHONY: all test-host qnx deploy test-target clean
all: test-host

# ---------- host ----------
$(HB)/test_%: tests/unit/test_%.c $(SHARED) $(CORE) $(HDRS) | $(HB)
	$(HOST_CC) $(HOST_CFLAGS) $(INC) -Itests/unit -o $@ $(filter %.c,$^)

test-host: $(UNIT_TESTS)
	@set -e; for t in $^; do $$t; done

# ---------- QNX ----------
qnx: $(QNX_BINS)

$(QB)/plant: qnx/plant/plant.c $(SHARED) $(QNXLIB) $(HDRS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/scale_resmgr: qnx/drivers/scale/scale_resmgr.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^ -lsecpol
$(QB)/td_telemetry: qnx/tools/td_telemetry.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^ -lsecpol
$(QB)/cpuprobe: qnx/tools/cpuprobe.c | $(QB)
	$(QCC) $(QCFLAGS) -o $@ $^ -lsecpol
$(QB)/test_phase_c: tests/target/test_phase_c.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^ -lsecpol
# Phase D: link the portable core (rules, state machine, interlock logic) into the QNX processes
QDEPS := $(SHARED) $(QNXLIB) $(CORE) $(HDRS)
$(QB)/arm_resmgr: qnx/drivers/arm/arm_resmgr.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/interlock: qnx/interlock/interlock.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/rules: qnx/rules/rules.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/controller: qnx/controller/controller.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/tdctl: qnx/tools/tdctl.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/test_phase_d: tests/target/test_phase_d.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
# Phase E: untrusted AI gateway (Zone B) and safety/security tests
$(QB)/gateway: qnx/gateway/gateway.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/test_phase_e: tests/target/test_phase_e.c $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol

# ---------- target (QEMU via ssh on localhost:$(SSH_PORT)) ----------
SSH_PORT ?= 2222
SSH_OPTS := -i $(HOME)/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
TGT      := root@127.0.0.1
TDIR     := /data/home/root/truedraw

deploy: qnx
	ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'mkdir -p $(TDIR)/bin $(TDIR)/log $(TDIR)/etc $(TDIR)/orders; [ -f $(TDIR)/bin/td_start.sh ] && sh $(TDIR)/bin/td_start.sh stop; true'
	scp $(SSH_OPTS) -P $(SSH_PORT) $(QNX_BINS) qnx/tools/td_start.sh $(TGT):$(TDIR)/bin/
	scp $(SSH_OPTS) -P $(SSH_PORT) data/druglib.txt $(TGT):$(TDIR)/etc/
	scp $(SSH_OPTS) -P $(SSH_PORT) data/orders/*.txt $(TGT):$(TDIR)/orders/

test-target: deploy
	ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'TD_TODAY=$(shell date +%Y-%m) sh $(TDIR)/bin/td_start.sh restart && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_c && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_d && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_e'

$(HB) $(QB):
	mkdir -p $@

clean:
	rm -rf build
