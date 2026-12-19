#ifndef SB_XMLTV_LIVE_H
#define SB_XMLTV_LIVE_H

#include "core/stremio.h"
#include "core/xmltv_guide.h"

const char *xmltv_live_url(void);
int xmltv_live_set_url(const char *url);
unsigned xmltv_live_revision(void);
uint64_t xmltv_live_channel_key(const char *id);
int xmltv_live_channel(const char *id);
/* Borrowed on the UI thread. Valid until the next refresh or URL change. */
const XmltvGuide *xmltv_live_guide(void);
void xmltv_live_catalog(ItemList *items);
void xmltv_live_start(const Item *channel);
void xmltv_live_cancel(void);
void xmltv_live_tick(void);
int xmltv_live_retry_source(void);

#endif
