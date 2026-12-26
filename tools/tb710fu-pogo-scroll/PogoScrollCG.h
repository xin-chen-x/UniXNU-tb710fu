/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef TB710FU_POGO_SCROLL_CG_H
#define TB710FU_POGO_SCROLL_CG_H

#include <stddef.h>
#include <stdint.h>

#include "PogoScrollEngine.h"

#ifdef __cplusplus
extern "C" {
#endif

struct pogo_scroll_cg {
    void *source;           /* CFRetain'ed CGEventSourceRef, opaque to C tests */
};

int pogo_scroll_cg_open(struct pogo_scroll_cg *cg);
void pogo_scroll_cg_close(struct pogo_scroll_cg *cg);
void pogo_scroll_cg_post(struct pogo_scroll_cg *cg,
                         const struct pogo_scroll_event *event);

/* 1 = natural scrolling, 0 = non-natural, -1 = preference unavailable. */
int pogo_scroll_cg_natural_scrolling(void);
int pogo_scroll_cg_post_event_access(void);
void pogo_scroll_cg_request_post_event_access(void);

#ifdef __cplusplus
}
#endif

#endif /* TB710FU_POGO_SCROLL_CG_H */
