# IPC contracts

Source of truth: `shared/ipc/td_ipc.h` (wire format) and `shared/ipc/td_scale_dev.h` (`/dev/scale` devctl API).
Validation code: `shared/ipc/td_ipc.c` (portable; host-tested by `tests/unit/test_td_ipc.c`, enforced on target).

## Contract v1 — native QNX message passing (`MsgSend` / `MsgReceive` / `MsgReply`)

Every message starts with a 16-byte header:

| Field | Type | Rule |
|---|---|---|
| `type` | u16 | first field (QNX convention); TrueDraw types are `0x1000+`, above `_IO_MAX` (0x1FF), so never confused with QNX system messages. Replies set bit `0x8000`. |
| `version` | u16 | must equal `TD_IPC_VERSION` (1) → else `EPROTO` |
| `length` | u32 | must equal the exact struct size for the type **and** the bytes actually received → else `EBADMSG` |
| `seq` | u32 | sender's sequence number; a reply must echo it → else rejected as `EBADMSG` (stale/out-of-order reply) |
| `reserved` | u32 | must be 0 → else `EBADMSG` |

Unknown types → `ENOSYS`. QNX system messages arriving on a TrueDraw channel → `ENOSYS`.

**Timeouts:** every request is sent through `td_send()` (`qnx/lib/td_qnx.c`), which arms `TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, …)` before `MsgSend()`. Servers created with `name_attach()` have `_NTO_CHF_UNBLOCK` set (QNX 8.0 docs), so a server must answer the `_PULSE_CODE_UNBLOCK` pulse; the plant replies `MsgError(rcvid, ETIMEDOUT)`. Values are integers on the wire (mass in µg, time in ns) — no floats.

| Message | Direction | Request | Reply |
|---|---|---|---|
| `TD_MSG_SCALE_READ` (0x1001) | scale driver → plant | header only | `status`, `mass_ug` (i64), `sample_ns` (u64, plant CLOCK_MONOTONIC) |
| `TD_MSG_SET_LOAD` (0x1002) | test/fault hook → plant | `load_ug` | ack |
| `TD_MSG_SET_FAULT` (0x1003) | test/fault hook → plant | `fault` (NONE/DROPOUT/DRIFT), `drift_ug_per_s` | ack; unknown fault → `EINVAL` |

The plant registers `/dev/name/local/truedraw_plant`. `SET_LOAD`/`SET_FAULT` form the fault-injection channel; restricting who may use it is a Phase E security-policy item.

## `/dev/scale` (resource manager, devctl)

| Operation | Behaviour |
|---|---|
| `devctl(fd, TD_DCMD_SCALE_READ, &td_scale_sample_t, …)` | Samples the plant now (50 ms budget) and returns `{version, flags, seq, mass_ug, sample_ns, age_ns, consecutive_failures, last_error}` |
| `read()` | Same sample as one text line, then EOF (`cat /dev/scale`) |
| `write()` | `EROFS` |
| unknown `dcmd` | `ENOTTY` (QNX 8.0 `devctl()` docs: "the device doesn't support the dcmd command") |

Flags: `VALID` — fresh sample from this read; `STALE` — this read failed, value is the last good sample and `age_ns` keeps growing; `FAULT` — ≥3 consecutive failures. **Consumers must treat STALE/FAULT as "no data".** The driver cannot detect drift on its own (test C-18); drift detection is the job of the independent cross-check (Phase F).
