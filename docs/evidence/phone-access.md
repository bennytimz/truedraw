# Opening the console on a phone (read-only)

```
tools/phone_view.sh start     # starts the read-only bridge, asks Windows (one UAC prompt) for the port forward, prints the URL
tools/phone_view.sh status
tools/phone_view.sh stop      # stops the bridge, removes the forward and the firewall rule
```
The URL is `http://<Windows Wi-Fi address>:8081/` (the script prints it). The phone must be on the **same Wi-Fi**. `#cell` is the 2D view and `#cell/3d` opens the 3D twin directly.

## What is exposed, exactly

| Piece | Setting |
|---|---|
| Bridge in WSL2 | `tools/bridge.py --readonly --bind <WSL address> --port 8081` |
| Windows forward | one `netsh portproxy` rule: Windows Wi-Fi address:8081 → WSL address:8081 |
| Windows firewall | one inbound rule for TCP 8081, **local subnet only** |
| Not exposed | the command-capable bridge (port 8080, loopback only, never forwarded); the QNX ssh port; anything else |

**Read-only is enforced in the bridge, not only in the page:**
- `POST /api/action` always returns 403 and the command code path never runs.
- The bridge refuses to listen beyond loopback unless `--readonly` is given.
- The telemetry command it runs on the target is itself read-only: the `td_telemetry_t` security type is refused every command by the QNX policy (TEL-01..06).
- Responses carry a Content-Security-Policy, `nosniff` and no-referrer headers.
- At most 8 viewers; journal fetches are cached for 2 s, so many viewers cannot turn into many ssh calls.

**Checked on 2026-11-29** (through the Windows Wi-Fi address, the same path a phone takes except for the radio hop):
- the console page loads;
- `/api/mode` returns `readonly: true`;
- a command attempt (`f8-sash-open`) gets **403**;
- port 8080 is not reachable through the Windows address.

## What it does not do
- **No login.** Anyone on the same Wi-Fi who can reach the port can *watch* telemetry. Do not use it on a public or shared network.
- Some Wi-Fi networks (guest, hotspot, "client isolation") block phone-to-laptop traffic: then the URL will not load.
- The WSL address changes after `wsl --shutdown` or a reboot: run `tools/phone_view.sh start` again.
- The QR codes on certificates point at `http://127.0.0.1:8080/...` (the laptop). To make them open on a phone, generate them with `TD_AUDIT_BASE=http://<Wi-Fi address>:8081`.
- The browser's staleness check uses the browser's own clock (a phone's clock may differ from the laptop's by seconds).
