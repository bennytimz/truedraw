#include "td_interlock.h"

#include <stdio.h>
#include <string.h>

void td_ilk_init(td_ilk_t *k) { memset(k, 0, sizeof(*k)); k->state = TD_ILK_INHIBITED; }

static uint32_t conditions(const td_ilk_inputs_t *in, const td_ilk_limits_t *lim, uint64_t order_hash)
{
    uint32_t r = 0;
    if (order_hash == 0)                                   r |= TD_ILK_R_NO_REQUEST;
    if (in->rule_pass_hash == 0 || in->rule_pass_hash != order_hash) r |= TD_ILK_R_NO_RULE_PASS;
    if (!in->kit_ok)                                       r |= TD_ILK_R_KIT;
    if (!in->sash_closed)                                  r |= TD_ILK_R_SASH_OPEN;
    if (!in->scale_valid || in->scale_age_ns > lim->max_scale_age_ns) r |= TD_ILK_R_SCALE_STALE;
    if (in->hb_age_ns > lim->max_hb_age_ns)                r |= TD_ILK_R_HB_STALE;
    if (lim->max_force_mn > 0 && in->plunger_active && in->force_mn > lim->max_force_mn) r |= TD_ILK_R_FORCE;
    if (in->ctrl_safety_state)                             r |= TD_ILK_R_CTRL_STOP;
    return r;
}

uint32_t td_ilk_blockers(const td_ilk_inputs_t *in, const td_ilk_limits_t *lim)
{
    return conditions(in, lim, in->request_hash);
}

uint32_t td_ilk_try_arm(td_ilk_t *k, const td_ilk_inputs_t *in, const td_ilk_limits_t *lim, uint64_t now)
{
    if (k->state == TD_ILK_TRIPPED) return TD_ILK_R_TRIPPED;
    if (k->state == TD_ILK_ARMED) return in->request_hash == k->order_hash ? 0 : TD_ILK_R_WRONG_ORDER;
    uint32_t b = td_ilk_blockers(in, lim);
    if (b) return b;
    k->state = TD_ILK_ARMED;
    k->order_hash = in->request_hash;
    k->permit_seq++;
    k->permit_expiry_ns = now + lim->permit_ttl_ns;
    k->n_arms++;
    return 0;
}

uint32_t td_ilk_supervise(td_ilk_t *k, const td_ilk_inputs_t *in, const td_ilk_limits_t *lim, uint64_t now)
{
    if (k->state != TD_ILK_ARMED) return 0;
    uint32_t v = conditions(in, lim, k->order_hash);
    if (v) { td_ilk_trip(k, v); return v; }
    k->permit_expiry_ns = now + lim->permit_ttl_ns;
    return 0;
}

void td_ilk_trip(td_ilk_t *k, uint32_t reason)
{
    if (k->state != TD_ILK_TRIPPED) k->n_trips++;
    k->state = TD_ILK_TRIPPED;
    k->trip_reason |= reason;
    k->permit_expiry_ns = 0;
}

int td_ilk_reset(td_ilk_t *k, const char *operator_id)
{
    if (k->state != TD_ILK_TRIPPED || operator_id == NULL || operator_id[0] == 0) return -1;
    k->state = TD_ILK_INHIBITED;
    k->trip_reason = 0;
    k->order_hash = 0;
    return 0;
}

void td_ilk_disarm(td_ilk_t *k)
{
    if (k->state == TD_ILK_ARMED) { k->state = TD_ILK_INHIBITED; k->permit_expiry_ns = 0; }
}

uint32_t td_ilk_permit_check(td_ilk_t *k, uint64_t order_hash, uint32_t permit_seq, uint64_t now)
{
    uint32_t r = 0;
    if (k->state == TD_ILK_TRIPPED)                 r |= TD_ILK_R_TRIPPED;
    else if (k->state != TD_ILK_ARMED)              r |= TD_ILK_R_NOT_ARMED;
    if (order_hash == 0 || order_hash != k->order_hash) r |= TD_ILK_R_WRONG_ORDER;
    if (permit_seq == 0 || permit_seq != k->permit_seq) r |= TD_ILK_R_WRONG_SEQ;
    if (now >= k->permit_expiry_ns)                 r |= TD_ILK_R_EXPIRED;
    if (r) k->n_permit_denied++; else k->n_permit_ok++;
    return r;
}

/* Copy the ID part (before '|') of a barcode and find EXP=. */
static int parse_barcode(const char *bc, char *id, unsigned idn, char *exp, unsigned expn)
{
    if (!bc || !*bc) return -1;
    const char *bar = strchr(bc, '|');
    unsigned l = bar ? (unsigned)(bar - bc) : (unsigned)strlen(bc);
    if (l == 0 || l >= idn) return -1;
    memcpy(id, bc, l); id[l] = 0;
    exp[0] = 0;
    const char *e = strstr(bc, "|EXP=");
    if (e) {
        e += 5;
        unsigned el = 0;
        while (e[el] && e[el] != '|' && el + 1 < expn) { exp[el] = e[el]; el++; }
        exp[el] = 0;
    }
    return 0;
}

const char *td_kit_check(const td_order_t *o, const char *drug_bc, const char *dil_bc, const char *today)
{
    char id[TD_ID_LEN], exp[16];
    if (parse_barcode(drug_bc, id, sizeof(id), exp, sizeof(exp))) return "drug barcode unreadable";
    if (strcmp(id, o->product_id)) return "drug vial does not match order";
    if (!exp[0] || strlen(exp) != 7) return "drug expiry missing";
    if (strcmp(exp, today) < 0) return "drug vial expired";
    if (parse_barcode(dil_bc, id, sizeof(id), exp, sizeof(exp))) return "diluent barcode unreadable";
    if (strcmp(id, o->diluent_id)) return "diluent does not match order";
    if (!exp[0] || strlen(exp) != 7) return "diluent expiry missing";
    if (strcmp(exp, today) < 0) return "diluent expired";
    return NULL;
}

const char *td_ilk_state_str(uint32_t s)
{
    switch (s) { case TD_ILK_INHIBITED: return "INHIBITED"; case TD_ILK_ARMED: return "ARMED";
                 case TD_ILK_TRIPPED: return "TRIPPED"; default: return "INVALID"; }
}

const char *td_ilk_reason_str(uint32_t r, char *buf, unsigned n)
{
    static const struct { uint32_t b; const char *s; } t[] = {
        { TD_ILK_R_NO_RULE_PASS, "NO_RULE_PASS" }, { TD_ILK_R_KIT, "KIT" }, { TD_ILK_R_SASH_OPEN, "SASH_OPEN" },
        { TD_ILK_R_SCALE_STALE, "SCALE_STALE" }, { TD_ILK_R_HB_STALE, "HB_STALE" }, { TD_ILK_R_TRIPPED, "TRIPPED" },
        { TD_ILK_R_NOT_ARMED, "NOT_ARMED" }, { TD_ILK_R_WRONG_ORDER, "WRONG_ORDER" }, { TD_ILK_R_WRONG_SEQ, "WRONG_SEQ" },
        { TD_ILK_R_EXPIRED, "EXPIRED" }, { TD_ILK_R_NO_REQUEST, "NO_REQUEST" }, { TD_ILK_R_MASS, "MASS" },
        { TD_ILK_R_FORCE, "FORCE" }, { TD_ILK_R_CTRL_STOP, "CTRL_STOP" }, { TD_ILK_R_RESTARTED, "ILK_RESTARTED" },
    };
    buf[0] = 0;
    if (!r) { snprintf(buf, n, "NONE"); return buf; }
    unsigned used = 0;
    for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (r & t[i].b) {
            int w = snprintf(buf + used, n - used, "%s%s", used ? "|" : "", t[i].s);
            if (w < 0 || (unsigned)w >= n - used) break;
            used += (unsigned)w;
        }
    return buf;
}
