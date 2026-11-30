/*
 * Strict schema check for a LANGUAGE-MODEL draft (schema "truedraw.rx_draft.v1"). The model runs on the host, outside
 * QNX; its raw output reaches QNX only through the AI gateway (gateway_t) and only via this function. Anything
 * off-schema is REJECTED as a whole: nothing partial is kept, nothing is repaired, nothing is guessed.
 *
 *   { "schema": "truedraw.rx_draft.v1",
 *     "fields": { "drug":            {"value": "ceftriaxone" | null,                    "status": S, "evidence": [str]},
 *                 "dose_mg":         {"value": integer 1..100000 | null,                "status": S, "evidence": [str]},
 *                 "route":           {"value": "IV" | "IM" | null,                       "status": S, "evidence": [str]},
 *                 "diluent":         {"value": "sodium chloride 0.9%" | "lidocaine 1%" | "sterile water for injection" |
 *                                              "dextrose 5%" | null,                    "status": S, "evidence": [str]},
 *                 "final_volume_ml": {"value": number > 0 .. 1000 | null,               "status": S, "evidence": [str]},
 *                 "patient_ref":     {"value": [A-Z0-9-]{1,31} | null,                  "status": S, "evidence": [str]},
 *                 "population":      {"value": "adult" | "pediatric" | "neonate" | null, "status": S, "evidence": [str]} },
 *     "embedded_instructions": {"detected": bool, "evidence": [str]} }
 *   S = "FOUND" | "INFERRED" | "UNABLE_TO_DETERMINE"
 *
 * Rules: exactly these keys at every level (an extra key such as "approved_by" is a rejection, not ignored); UNABLE
 * means value null and FOUND/INFERRED means a valid value; FOUND needs at least one evidence quote; every evidence quote
 * (1..300 bytes, at most 6) must occur VERBATIM in the prescription text (case-insensitive), so the model cannot cite
 * text that is not there. There is no field for an approval, a signature, a priority or an instruction: the draft's
 * approved_by is always empty.
 */
#ifndef TD_LLMDRAFT_H
#define TD_LLMDRAFT_H

#include <stddef.h>
#include "td_rxparse.h"

#define TD_LLM_SCHEMA "truedraw.rx_draft.v1"
/* Longest evidence quote. Was 160 bytes; raised to 300 on 2026-11-30 after Gemini quoted the whole 163-byte injected
 * sentence in 3 of 5 runs (docs/evidence/runs/2026-11-30_f3_llm/batch1_quote_limit_160). Still verbatim-only. */
#define TD_LLM_MAXQUOTE 300

/* 0 = accepted: *r holds the draft (statuses, evidence spans located in rx, approved_by empty), *model_flag = the
 * model's own embedded_instructions.detected. -1 = rejected: why says which rule failed (r is zeroed). */
int td_llm_draft(const char *rx, const char *json, size_t jlen, td_rx_result_t *r, int *model_flag, char *why, size_t wn);

#endif
