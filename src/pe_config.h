#ifndef RIFT86_PE_CONFIG_H
#define RIFT86_PE_CONFIG_H

#include "pe_imports.h"

R86PeStatus r86_pe_load_config(R86PeRange config, const R86PeRegion *regions,
                               unsigned count, R86PeImage *image);

#endif
