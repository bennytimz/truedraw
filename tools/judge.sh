#!/bin/bash
# make judge: from a clean clone -> host tests -> build QNX binaries -> bake the SECURE image (security policy
# enforcing) -> boot QEMU -> run every on-target test (F1-F9 + core) -> power-cut test -> replay/certificate
# export -> F1-F9 scorecard. Output: build/judge/.
#
# Needs: Ubuntu x86_64 with QEMU (qemu-system-x86_64), a QNX SDP 8.0 installation under YOUR OWN QNX licence
# (free non-commercial licences are available from QNX), and its environment script. We do not distribute a
# built QNX image: the judge builds it from source with mkqnximage.
#   QNX_ENV=~/qnx800/qnxsdp-env.sh make judge      (JUDGE_POWERCUT=0 to skip the ~4 min power-cut test)
# OPTIONAL, online: JUDGE_LLM=1 with GEMINI_API_KEY in .env.local adds F3-LLM (real Gemini drafts of the F3 text, contained
# by the QNX gateway). Without it the judge is fully offline; F3-LLM shows NOT RUN and does not affect the verdict.
set -u
cd "$(dirname "$0")/.."
OUT=build/judge; mkdir -p $OUT
LOG=$OUT/judge.log; : > $LOG
say() { echo "== $*" | tee -a $LOG; }
QNX_ENV=${QNX_ENV:-$HOME/qnx800/qnxsdp-env.sh}
if [ -z "${QNX_TARGET:-}" ]; then
    [ -f "$QNX_ENV" ] || { echo "QNX SDP 8.0 environment not found (set QNX_ENV=/path/to/qnxsdp-env.sh)"; exit 2; }
    # shellcheck disable=SC1090
    source "$QNX_ENV" >/dev/null
fi
command -v mkqnximage >/dev/null || { echo "mkqnximage not found after sourcing $QNX_ENV"; exit 2; }
command -v qemu-system-x86_64 >/dev/null || { echo "qemu-system-x86_64 not installed (sudo apt install qemu-system-x86)"; exit 2; }
[ -w /dev/kvm ] && say "KVM: available" || say "KVM: NOT available -> TCG emulation (slow; timing figures not representative)"
if [ ! -f ~/.ssh/truedraw_qnx ]; then
    say "creating a local ssh key for the QEMU target (~/.ssh/truedraw_qnx, no passphrase, used only for 127.0.0.1:2222)"
    ssh-keygen -q -t ed25519 -N "" -f ~/.ssh/truedraw_qnx -C truedraw-qemu-target
fi
say "host: $(uname -srm); $(qemu-system-x86_64 --version | head -1); QNX_TARGET=$QNX_TARGET; commit $(git describe --always --dirty 2>/dev/null)"
say "1/6 host unit tests";        make -s test-host 2>&1 | grep -E "RESULT|FAIL|error" | tee -a $LOG
say "2/6 build + bake secure image"; make -s image IMAGE=secure >> $LOG 2>&1 || { echo "image build failed (see $LOG)"; exit 1; }
say "3/6 boot the QNX target";             make -s boot IMAGE=secure >> $LOG 2>&1 || {
    echo "boot failed (see $LOG)"
    # the usual cause: another QEMU (e.g. from a different checkout) already holds the ssh forward port
    command -v ss >/dev/null && ss -ltnp 2>/dev/null | grep -q '127.0.0.1:2222 ' && echo "port 127.0.0.1:2222 is already in use: $(ss -ltnp 2>/dev/null | grep '127.0.0.1:2222 ' | grep -o 'users:.*'). Stop that VM and re-run."
    exit 1; }
SSH="ssh -i $HOME/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p 2222 root@127.0.0.1"
$SSH true 2>>$LOG || { echo "the target booted but ssh to root@127.0.0.1:2222 fails (see $LOG); no test can run"; exit 1; }
TD=/system/truedraw/bin
say "4/6 on-target tests (secure image)"
$SSH "sh $TD/td_start.sh restart" | tee -a $OUT/target.txt
for t in test_phase_c test_phase_d test_phase_e test_phase_f test_ai test_ilk_loss; do
    $SSH "sh $TD/td_start.sh test $TD/$t" >> $OUT/target.txt 2>&1
    grep "RESULT" $OUT/target.txt | tail -n 1 | tee -a $LOG
done
$SSH "sh $TD/td_start.sh restart" > /dev/null      # fresh cell after the interlock-loss test (it ends with a reset interlock, but start clean anyway)
if [ "${JUDGE_POWERCUT:-1}" = 1 ]; then
    say "5/6 power-cut test";     tests/host/power_cut.sh >> $OUT/target.txt 2>&1; grep "RESULT power_cut" $OUT/target.txt | tee -a $LOG
else say "5/6 power-cut test skipped (JUDGE_POWERCUT=0)"; fi
if [ "${JUDGE_LLM:-0}" = 1 ] && python3 -c "import sys; sys.path.insert(0,'tools'); import llm_draft; sys.exit(0 if llm_draft.key_available() else 1)"; then
    say "optional F3-LLM (online, Gemini; JUDGE_LLM=1)"
    python3 tools/f3_llm.py --runs "${JUDGE_LLM_RUNS:-3}" --out $OUT/f3_llm >> $OUT/target.txt 2>&1
    grep "RESULT f3_llm" $OUT/target.txt | tail -n 1 | tee -a $LOG
    $SSH "sh $TD/td_start.sh restart" > /dev/null
else say "optional F3-LLM skipped (online; set JUDGE_LLM=1 with GEMINI_API_KEY in .env.local)"; fi
say "6/6 replay + certificates"; python3 tools/replay.py --ssh --out $OUT/replay | tee -a $LOG
python3 tools/scorecard.py $OUT/target.txt $OUT/scorecard.json | tee $OUT/scorecard.txt | tee -a $LOG
rc=${PIPESTATUS[0]}
echo "Artifacts: $OUT/ (target.txt = raw test output, scorecard.txt/json, replay/ = journal timeline + certificates)"
exit $rc
