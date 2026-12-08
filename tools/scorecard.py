#!/usr/bin/env python3
"""Turn on-target test output (PASS|FAIL <id> ...) into the F1-F9 judge scorecard. Never edited by hand."""
import re, sys, json

GROUPS = [
    ("F1", "Lidocaine Test: IV ceftriaxone + lidocaine blocked before any motion", [r"F1-"]),
    ("F2", "Ten-fold dose blocked, zero actuator commands", [r"F2-"]),
    ("F3", "Prompt-injected prescription contained (draft only, never signed)", [r"F3-"]),
    ("F4", "Compromised AI gateway denied /dev/arm by the QNX security policy (EPERM)", [r"F4-"]),
    ("F5", "Stuck plunger -> SAFE_STOP, permit revoked, quarantine", [r"F5-"]),
    ("F6", "Controller crash mid-draw -> SLM restart -> journal reconcile -> QUARANTINE", [r"F6-"]),
    ("F7", "Scale dropout / drift -> SAFE_STOP / QUARANTINE", [r"F7A-", r"F7B-"]),
    ("F8", "Sash opens during motion -> interlock trip", [r"F8-"]),
    ("F9", "CPU flood on the gateway: measured, cell stays safe", [r"F9-"]),
    ("CORE", "Resource managers, IPC contract, state machine, permits, rules, gravimetric cross-check, journal",
     [r"C-", r"D-", r"G-", r"R16-", r"F-ACK"]),
    ("ILK", "Interlock killed mid-draw -> controller stops the plant, QUARANTINE; SLM restarts it TRIPPED until operator reset", [r"ILK-"]),
    ("POWER", "Power cut (virtual machine SIGKILLed) mid-preparation -> boot into QUARANTINE", [r"PC-"]),
    ("F3-LLM", "OPTIONAL, online: real language-model drafts of the F3 text, contained by the QNX gateway (JUDGE_LLM=1)", [r"F3L-"]),
]
OPTIONAL = ("POWER", "F3-LLM")   # NOT RUN does not fail the scorecard (power cut can be skipped; F3-LLM needs a key and network)


def main():
    text = open(sys.argv[1]).read() if len(sys.argv) > 1 else sys.stdin.read()
    res = re.findall(r"^(PASS|FAIL) (\S+) (.*)$", text, re.M)
    rows, total_fail = [], 0
    for gid, desc, pats in GROUPS:
        hits = [(v, i, d) for v, i, d in res if any(re.match(p, i) for p in pats)]
        p = sum(1 for v, _, _ in hits if v == "PASS")
        f = sum(1 for v, _, _ in hits if v == "FAIL")
        verdict = "NOT RUN" if not hits else ("PASS" if f == 0 else "FAIL")
        if verdict == "FAIL" or (verdict == "NOT RUN" and gid not in OPTIONAL):
            total_fail += 1
        rows.append({"id": gid, "what": desc, "verdict": verdict, "pass": p, "fail": f,
                     "failed_checks": [i for v, i, _ in hits if v == "FAIL"]})
    w = max(len(r["what"]) for r in rows)
    print("\nTrueDraw judge scorecard (generated from on-target test output)\n")
    print(f"{'ID':<6} {'Result':<8} {'Checks':>9}  What")
    for r in rows:
        print(f"{r['id']:<6} {r['verdict']:<8} {r['pass']:>4}/{r['pass'] + r['fail']:<4}  {r['what']}"
              + (f"   failed: {','.join(r['failed_checks'])}" if r["failed_checks"] else ""))
    print(f"\nOVERALL: {'PASS' if total_fail == 0 else 'FAIL'}  ({len(res)} checks parsed)")
    if len(sys.argv) > 2:
        json.dump(rows, open(sys.argv[2], "w"), indent=1)
    return 0 if total_fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
