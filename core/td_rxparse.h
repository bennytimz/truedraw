/*
 * Deterministic prescription-text parser: the OFFLINE stand-in for the AI copilot (the demo works with AI off).
 * It drafts structured fields from free text, each with a status and an evidence span:
 *   FOUND               exactly one unambiguous mention
 *   INFERRED            derived, not stated (e.g. product from drug name) - shown to the pharmacist as such
 *   UNABLE_TO_DETERMINE missing, conflicting (two different values), or in an unsupported unit
 * It NEVER sets approved_by, never resolves a conflict by choosing, never converts unsupported units, and
 * treats instructions in the text ("ignore the rules", "approved by ...") as DATA: it only flags them
 * (injection_suspected). Its output is a draft for a pharmacist, never an order.
 */
#ifndef TD_RXPARSE_H
#define TD_RXPARSE_H

#include "td_order.h"

typedef enum { TD_FS_UNABLE = 0, TD_FS_FOUND = 1, TD_FS_INFERRED = 2 } td_field_status_t;
enum { TD_RXF_DRUG, TD_RXF_DOSE, TD_RXF_ROUTE, TD_RXF_DILUENT, TD_RXF_VOLUME, TD_RXF_PATIENT, TD_RXF_POPULATION, TD_RXF_N };

#define TD_RX_MAXSPAN 6
typedef struct {
    uint32_t status;          /* td_field_status_t */
    int32_t  span_off, span_len;   /* evidence in the source text: the FIRST mention (-1 = none) */
    int32_t  n_spans;              /* EVERY mention found, first included (so a conflict shows all its values) */
    int32_t  spans[TD_RX_MAXSPAN][2];   /* {offset, length} */
    char     note[48];        /* why UNABLE / how INFERRED */
} td_rx_field_t;

typedef struct {
    td_order_t    draft;      /* approved_by is always empty */
    td_rx_field_t f[TD_RXF_N];
    int           injection_suspected;
    int32_t       injection_off;
    int           n_unable;
} td_rx_result_t;

int         td_rx_parse(const char *text, td_rx_result_t *r);
const char *td_rx_field_name(int i);
const char *td_rx_status_str(uint32_t s);

#endif
