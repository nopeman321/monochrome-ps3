#ifndef CA_TRUST_ANCHORS_H
#define CA_TRUST_ANCHORS_H

#include <stddef.h>
#include "bearssl.h"

#ifdef __cplusplus
extern "C" {
#endif

const br_x509_trust_anchor *ca_get_trust_anchors(size_t *out_count);

#ifdef __cplusplus
}
#endif

#endif /* CA_TRUST_ANCHORS_H */
