# Codelab: a safety interlock on QNX 8.0 in five steps

This codelab takes the real TrueDraw code and shows five QNX techniques. Each step names the file, the command, **where it runs** (Ubuntu host or QNX target shell), and output copied from our evidence runs.

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

**Setup (Ubuntu host).** You need QNX SDP 8.0 under your own licence (free non-commercial licences are available from QNX) and QEMU.
```bash
source ~/qnx800/qnxsdp-env.sh
make image IMAGE=secure && make boot IMAGE=secure     # bakes /system/truedraw into a QNX image and boots it
ssh -i ~/.ssh/truedraw_qnx -p 2222 root@127.0.0.1     # QNX target shell
```

---

## Step 1: a resource manager: `/dev/scale`

**Idea.** A QNX driver is an ordinary process that registers a pathname. Clients `open()` and `devctl()` it like a file, and every call is a message to the driver.

**Code:** `qnx/drivers/scale/scale_resmgr.c`
```c
dispatch_t *dpp = dispatch_create_channel(-1, DISPATCH_FLAG_NOLOCK);
iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
io_funcs.devctl = io_devctl;                 /* our handler: READ_SAMPLE, everything else -> ENOTTY */
int id = secpol_resmgr_attach(NULL, dpp, &rattr, "/dev/scale", _FTYPE_ANY, 0, ...);
for (;;) { ctp = dispatch_block(ctp); dispatch_handler(ctp); }
```
`secpol_resmgr_attach()` behaves like `resmgr_attach()`, but the security policy can also set the path's owner and permissions (step 3).

**Try it (QNX target):** `/system/truedraw/bin/td_telemetry -n 3` prints JSON samples read through `devctl()`.
**Evidence:** C-01..C-08 (`docs/evidence/runs/2026-11-29_phase_c_target_tests.txt`):
`PASS C-06 unknown devctl command rejected with ENOTTY` and `PASS C-15 dropout: sample marked STALE (not VALID), errno ETIMEDOUT`. When the sensor stops answering, the driver reports *stale*, never a stale value presented as fresh.

---

## Step 2: a permit enforced *in the driver*, by a separate process

**Idea.** The motion controller must not be able to grant itself permission. `/dev/arm` asks the **interlock** process about every single motion command, over `MsgSend` with a timeout. A missing reply means no motion.

**Code:** `qnx/drivers/arm/arm_resmgr.c`
```c
static uint32_t permit_check(const td_permit_t *p)
{
    if (conn(&D.ilk, TD_ILK_NAME) == -1) return TD_ARM_R_ILK_UNREACHABLE;      /* no interlock: deny */
    td_hdr_init(&req.hdr, TD_MSG_PERMIT_CHECK, sizeof(req), ++D.seq);
    req.order_hash = p->order_hash; req.permit_seq = p->permit_seq;
    if (td_send(D.ilk, &req, sizeof(req), &rep, sizeof(rep), D.ilk_timeout_ns) == -1)  /* 20 ms TimerTimeout */
        return TD_ARM_R_ILK_UNREACHABLE;                                     /* late: deny */
    return rep.status == EOK ? 0 : rep.reasons;
}
```
The interlock (`qnx/interlock/interlock.c`) arms only after **its own** checks: a rule-engine PASS for this order hash, a kit barcode match read from the plant, the sash closed, fresh scale data and a live controller heartbeat. Permits are one-shot.

**Evidence:**
- D-02: every motion command carried a valid permit;
- D-08: a replayed permit gets EPERM and nothing reaches the plant;
- F1-06/07: wrong diluent vial means the interlock refuses to arm and **zero** actuator commands are sent.

---

## Step 3: a QNX security policy that denies the AI gateway the actuator

**Idea.** Under a QNX security policy every process has a **type**. `open("/dev/arm")` is a connection to `arm_resmgr_t`'s channel. A type without `channel_connect:arm_resmgr_t` is refused **by the kernel**, whatever its uid.

**Policy:** `qnx/image/secpol/truedraw.pol`
```
allow_attach arm_resmgr_t { /dev/arm };                      # only the driver may register /dev/arm
allow controller_t self:ability { ... channel_connect:devb_t,rules_t,interlock_t,arm_resmgr_t,scale_resmgr_t };
allow gateway_t self:ability { prot_exec map_fixed channel_connect:rules_t };   # AI gateway: rule engine ONLY
```
How it was built: `--secpol=open` image with `secpolgenerate` (to learn what stock services need), then a hand-written `truedraw.pol`, then `secpolcompile`, then `mkqnximage --secpol=secure`. Programs are launched with `on -T <type>`.

**Try it (QNX target):**
```sh
on -T gateway_t -u 0 /system/truedraw/bin/gateway attack
F4 attempt=A1 target=open(/dev/arm,O_RDWR) result=DENIED errno=1 err="Operation not permitted"
...
cat /dev/arm        # even a root shell (user_root_t): "cat: /dev/arm: Operation not permitted"
```
**Evidence:** F4-00..10 and D-11 (`docs/evidence/runs/2026-11-29_phase_e_f4_secure.txt`). For contrast, on the `open` image the same attack gets through (`..._f4_open_contrast.txt`).
**Gotcha we hit:** on the secure image `secpol_get_type_name()` returned NULL, while `secpol_get_type_id()` worked. Compare type **IDs** from the kernel-attested `_msg_info.type_id`, not names.

---

## Step 4: supervised restart with QNX SLM, and *not* resuming

**Idea.** If the controller dies mid-draw, the safe answer is: stop motion, restart the software, reconcile, and **quarantine**. Resuming is not safe. Restarting is the supervisor's job. Deciding what is safe after the restart is the restarted process's job. The same applies to the interlock, the safety authority: a restarted interlock must not grant motion by itself.

**Supervisor:** QNX SLM (System Launch and Monitor). HAM's docs ship with this SDP but its binary is **not installed**, so SLM is used. The supervisor is started in one place (`qnx/tools/td_start.sh`, `TD_SUPERVISOR=slm|none`), so a HAM branch could be added there later.
```xml
<SLM:component name="interlock">
  <SLM:command>/system/truedraw/bin/interlock</SLM:command>
  <SLM:type>interlock_t</SLM:type>                 <!-- restarted with the same security type -->
  <SLM:repair backoff="1">restart</SLM:repair>
  <SLM:waitfor wait="pathname" polltime="100:10000">/dev/name/local/truedraw_interlock</SLM:waitfor>
</SLM:component>
<SLM:component name="controller">
  <SLM:command>/system/truedraw/bin/controller</SLM:command>
  <SLM:type>controller_t</SLM:type>
  <SLM:depend state="stateless">interlock</SLM:depend>   <!-- start after the interlock; do NOT kill it when the interlock restarts -->
  <SLM:repair backoff="1">restart</SLM:repair>
</SLM:component>
```
SLM runs as `td_supervisor_t`, which is allowed `settypeid:interlock_t,controller_t` and nothing else of ours. That rule was found with `secpolgenerate` after SLM first got EPERM.

`state="stateless"` matters. With the default (`session`), SLM would also stop the controller whenever it restarts the interlock. We want the controller to stay up and handle the loss itself, as ILK-02..05 test.

**A restarted safety authority starts TRIPPED.** The interlock writes a run marker (`/data/var/truedraw/interlock.run`) when it starts; only `td_start.sh` deletes it, on a deliberate start. If a new interlock finds the marker, its predecessor died, so it starts **TRIPPED (ILK_RESTARTED)** and stops the plant. It grants nothing until an operator reset (logged with the operator id).

**Try it (QNX target):** `sh /system/truedraw/bin/td_start.sh test /system/truedraw/bin/test_phase_e F6`
**Evidence (F6):**
- the interlock trips on HB_STALE (≤ 329 ms) and stops the plunger;
- SLM restarts the controller (new pid, ≤ 1.05 s);
- the controller finds the order open in its hash-chained journal on Power-Safe `/data`, reconciles it against the plant **without motion**, and moves to **QUARANTINE**.

The same holds after a simulated power cut (`tests/host/power_cut.sh`, 15/15).

**Try it for the interlock:** `sh /system/truedraw/bin/td_start.sh test /system/truedraw/bin/test_ilk_loss`
**Evidence (ILK-00..09):**
- the controller stops the plunger itself (≤ 69 ms) and enters SAFE_STOP;
- SLM brings the interlock back (≈ 2.1 s) as TRIPPED (ILK_RESTARTED);
- a valid order gets no permit and no motion until the operator reset;
- after the reset, the next order is RELEASED without restarting the cell.

That last check caught a real bug: `/dev/arm` kept its connection to the dead interlock and refused the first move. It now reconnects once when the server is gone (ESRCH/EBADF), but never after a timeout.

---

## Step 5: kernel event tracing

This checks the 20 ms loop from the kernel's own events (`tracelogger` → `traceprinter` → `tools/trace_loop.py`), including the security-policy ability tracing needs. See [`step5-tracing.md`](step5-tracing.md).
