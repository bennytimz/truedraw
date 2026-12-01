# TrueDraw build.
#   make test-host      build + run portable-module unit tests on the Ubuntu host (gcc)
#   make qnx            cross-build QNX 8.0 x86_64 binaries (needs: source ~/qnx800/qnxsdp-env.sh)
#   make image          bake them into a QNX image (IMAGE=secure|open|plain, default secure)
#   make boot           (re)boot that image in QEMU and wait for "Startup complete" (cell auto-starts)
#   make test-target    restart the cell on the running target and run the on-target tests
#   make target         image + boot + test-target
#   make judge          clean clone -> host tests -> secure image -> boot -> F1-F9 + power cut -> scorecard (build/judge/)
SHELL := /bin/bash

HOST_CC     ?= gcc
HOST_CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined
QCC         ?= qcc
# Software version stamped into the controller (and so into every certificate). "-dirty" = built from uncommitted
# changes: fine while developing, never for demo/evidence artifacts (use `make demo-image`, which refuses a dirty tree).
SW_VERSION  := $(shell git describe --always --dirty 2>/dev/null || echo unknown)
QCFLAGS     ?= -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -O2 -g -DTD_SW_VERSION=\"$(SW_VERSION)\"

INC      := -Ishared/ipc -Iqnx/lib -Icore
SHARED   := shared/ipc/td_ipc.c
HDRS     := $(wildcard core/*.h shared/ipc/*.h qnx/lib/*.h tests/unit/*.h)
CORE     := core/td_order.c core/td_druglib.c core/td_rules.c core/td_sm.c core/td_interlock.c core/td_journal.c core/td_grav.c core/td_rxparse.c core/td_json.c core/td_llmdraft.c
QNXLIB   := qnx/lib/td_qnx.c qnx/lib/td_server.c

HB := build/host
QB := build/qnx

UNIT_TESTS := $(HB)/test_td_ipc $(HB)/test_rules $(HB)/test_sm $(HB)/test_interlock $(HB)/test_journal $(HB)/test_grav $(HB)/test_rxparse $(HB)/test_llmdraft
QNX_BINS   := $(QB)/plant $(QB)/scale_resmgr $(QB)/td_telemetry $(QB)/test_phase_c $(QB)/cpuprobe \
              $(QB)/arm_resmgr $(QB)/interlock $(QB)/rules $(QB)/controller $(QB)/tdctl $(QB)/test_phase_d \
              $(QB)/gateway $(QB)/test_phase_e $(QB)/test_phase_f $(QB)/test_ai $(QB)/test_ilk_loss

.PHONY: all test-host qnx image demo-image boot test-target target judge qnx-proof clean FORCE
all: test-host

# ---------- host ----------
$(HB)/test_%: tests/unit/test_%.c $(SHARED) $(CORE) $(HDRS) | $(HB)
	$(HOST_CC) $(HOST_CFLAGS) $(INC) -Itests/unit -o $@ $(filter %.c,$^)

test-host: $(UNIT_TESTS)
	@set -e; for t in $^; do $$t; done
	python3 tests/host/test_geometry.py
	python3 tests/host/test_console_constants.py
	python3 tests/host/test_qr.py     # skips (exit 0) unless zxing-cpp and pillow are installed: it decodes the QR with an independent decoder

# ---------- QNX ----------
qnx: $(QNX_BINS)

# rewritten only when the version string changes, so the controller is rebuilt whenever the stamped version would differ
$(QB)/sw_version.stamp: FORCE | $(QB)
	@echo '$(SW_VERSION)' | cmp -s - $@ || echo '$(SW_VERSION)' > $@

$(QB)/plant: qnx/plant/plant.c $(SHARED) $(QNXLIB) $(HDRS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol
$(QB)/scale_resmgr: qnx/drivers/scale/scale_resmgr.c $(SHARED) $(QNXLIB) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $^ -lsecpol
$(QB)/td_telemetry: qnx/tools/td_telemetry.c $(SHARED) $(QNXLIB) core/td_interlock.c core/td_sm.c | $(QB)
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
$(QB)/controller: qnx/controller/controller.c $(QDEPS) $(QB)/sw_version.stamp | $(QB)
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

$(QB)/test_phase_f: tests/target/test_phase_f.c tests/target/td_target_test.h $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol

$(QB)/test_ai: tests/target/test_ai.c tests/target/td_target_test.h $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol

$(QB)/test_ilk_loss: tests/target/test_ilk_loss.c tests/target/td_target_test.h $(QDEPS) | $(QB)
	$(QCC) $(QCFLAGS) $(INC) -o $@ $(filter %.c,$^) -lsecpol

# ---------- target (QEMU via ssh on localhost:$(SSH_PORT)) ----------
SSH_PORT ?= 2222
SSH_OPTS := -i $(HOME)/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
TGT      := root@127.0.0.1
TDIR     := /system/truedraw
IMAGE    ?= secure
VMDIR_secure := qnx/image/vm-secure
VMDIR_open   := qnx/image/vm-secpol
VMDIR_plain  := qnx/image/vm-plain
VMDIR    := $(VMDIR_$(IMAGE))

image: qnx
	qnx/image/build-image.sh $(IMAGE)

# The image to record demos and evidence from: refuses uncommitted changes, so no certificate can say "-dirty".
demo-image:
	@test -z "$$(git status --porcelain --untracked-files=no)" || { echo "demo-image: uncommitted changes (certificates would carry a -dirty version). Commit first:"; git status --short --untracked-files=no; exit 1; }
	$(MAKE) image IMAGE=secure
	@echo "demo-image: software version $(SW_VERSION)"

boot:
	@for d in $(VMDIR_secure) $(VMDIR_open) $(VMDIR_plain) qnx/image/vm; do [ -f $$d/output/qemu.pid ] && TD_VM=$(CURDIR)/$$d qnx/image/run-qemu.sh --stop >/dev/null; done; true
	TD_VM=$(CURDIR)/$(VMDIR) qnx/image/run-qemu.sh
	@for i in $$(seq 1 90); do grep -q "Startup complete" $(VMDIR)/output/qemu.out 2>/dev/null && break; sleep 1; done; \
	  grep -q "Startup complete" $(VMDIR)/output/qemu.out || { echo "boot: no 'Startup complete' within 90 s"; tail -20 $(VMDIR)/output/qemu.out; exit 1; }
	@for i in $$(seq 1 30); do ssh $(SSH_OPTS) -o ConnectTimeout=2 -p $(SSH_PORT) $(TGT) true 2>/dev/null && break; sleep 1; done
	@grep -E "td_start" $(VMDIR)/output/qemu.out || true

test-target:
	ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'sh $(TDIR)/bin/td_start.sh restart && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_c && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_d && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_e && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_phase_f && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_ai && sh $(TDIR)/bin/td_start.sh test $(TDIR)/bin/test_ilk_loss; rc=$$?; if [ $$rc -ne 0 ]; then for f in interlock controller plant arm; do echo "== FAILURE LOG $$f (last 40 lines, before the restart wipes it)"; tail -n 40 /data/var/truedraw/log/$$f.log; done; fi; sh $(TDIR)/bin/td_start.sh restart >/dev/null; exit $$rc'

target: image boot test-target

# For the demo video: QNX version and the running TrueDraw processes, straight from the target (booted with make boot).
# In the QNX shell itself, type:  uname -a; pidin -f an | grep truedraw
qnx-proof:
	@ssh $(SSH_OPTS) -p $(SSH_PORT) $(TGT) 'uname -a; pidin -f an | grep truedraw'

judge:
	tools/judge.sh

$(HB) $(QB):
	mkdir -p $@

clean:
	rm -rf build
