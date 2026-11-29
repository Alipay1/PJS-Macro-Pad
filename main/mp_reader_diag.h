#pragma once

#include "sdmmc_cmd.h"

#ifdef MP_READER_DIAGNOSTICS
void mp_reader_diag_begin(void);
void mp_reader_diag_probe(sdmmc_card_t *card);
void mp_reader_diag_end(void);
#else
static inline void mp_reader_diag_begin(void) {}
static inline void mp_reader_diag_probe(sdmmc_card_t *card) { (void)card; }
static inline void mp_reader_diag_end(void) {}
#endif
