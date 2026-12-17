#ifndef SB_TUNARR_H
#define SB_TUNARR_H

#include "core/stremio.h"

typedef void (*TunarrCatalogCb)(ItemList *items, int cached, void *ud);

const char *tunarr_base(void);
int tunarr_channel(const char *id);
void tunarr_catalog(TunarrCatalogCb callback, void *ud);
void tunarr_start(const Item *channel);
void tunarr_cancel(void);
void tunarr_tick(void);
int tunarr_retry_source(void);

#endif
