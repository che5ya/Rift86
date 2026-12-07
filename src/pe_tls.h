#ifndef RIFT86_PE_TLS_H
#define RIFT86_PE_TLS_H

#include "pe_imports.h"

R86PeStatus r86_pe_load_tls(R86PeRange dir, const R86PeRegion *regions,
                            unsigned count, R86PeImage *image);

#endif
