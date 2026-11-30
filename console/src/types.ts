// Telemetry line format v2 (qnx/tools/td_telemetry.c -s), relayed by tools/bridge.py with rx_ms/link added.
export type Down = { ok: 0; errno: number };
export type Ctrl = {
  ok: 1; origin: "software"; state: string; safety: number; order: string; order_hash: string; last: string;
  transitions: number; rejected: number; ticks: number; overruns: number; period_ns: number; max_late_ns: number;
  max_exec_ns: number; late_hist: number[]; journal_records: number; journal_queue_max: number; journal_errors: number;
  final_volume_ul?: number; dose_mg?: number;   // of the order the controller holds (0 = none)
  /** timing window since the last operator reset (the since-start fields above are never reset) */
  win?: { start_ns: number; ticks: number; overruns: number; max_late_ns: number; max_exec_ns: number; worst_log_ns: number;
    worst_lock_ns: number; worst_ipc_ns: number; worst_scale_ns: number; worst_arm_ns: number; worst_state: string; resets: number; late_hist: number[];
    /** guest-stall probe: how much of the slowest tick fell inside a host pause of the guest; pauses this window */
    worst_stall_ns?: number; stalls?: number; stall_max_ns?: number; age_ns?: number };
  stalls?: number; stall_max_ns?: number;   // since start
};
export type Ilk = {
  ok: 1; origin: "software"; state: string; reasons: string; permit_seq: number; order_hash: string; arms: number;
  trips: number; permit_ok: number; permit_denied: number; identity_rejects: number; detail: string;
};
export type Arm = {
  ok: 1; origin: "simulated"; t_ns: number; station: number; target_station: number; moving: number; plunger_active: number;
  syringe_ul: number; plunger_remaining_ul: number; force_mn: number; force_limit_mn?: number; sash_closed: number; motion_cmds: number; stop_cmds: number;
  q1_mdeg: number; q2_mdeg: number; plunger_stuck: number;   // simulated SCARA joints (qnx/plant/plant.c); plunger_stuck is SIM TRUTH
  diluent_vial_ul?: number; drug_vial_ul?: number;           // liquid in the kit vials (SIM TRUTH)
};
export type Kit = { ok: 1; origin: "simulated"; drug: string; diluent: string; spare?: string };
export type Scale = { ok: 1; origin: "simulated"; seq: number; mass_ug: number; age_ns: number; valid: number; stale: number; fault: number; fails: number };
export type Telemetry = {
  v?: number; t_ns?: number; rx_ms?: number; link: "up" | "down";
  ctrl?: Ctrl | Down; ilk?: Ilk | Down; arm?: Arm | Down; scale?: Scale | Down; kit?: Kit | Down;
};
export type ActionResult = { action: string; label: string; rc: number; output: string; findings: Record<string, string>[]; ms: number; at: number;
  /** f3-gemini only: what the host-side drafter reported (never the key) and the model's raw text, verbatim */
  drafter?: { model?: string; model_version?: string; latency_ms?: number; finish_reason?: string; error?: string; attempts?: { model: string; result: string }[] };
  model_raw_output?: string };
export type Mode = { readonly: boolean; llm_available?: boolean; audit_base?: string };
export type Order = Record<string, string> & { file: string; comment: string };
