#ifndef SB_XMLTV_GUIDE_H
#define SB_XMLTV_GUIDE_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define XMLTV_MAX_CHANNELS 1000
#define XMLTV_MAX_CATEGORIES 256
#define XMLTV_SLOT_CATEGORIES 12

typedef struct {
  uint64_t key;
  char name[96], icon[300], number[20];
  unsigned major, minor;
  size_t feed_order;
} GuideChannel;

typedef struct {
  uint64_t channel;
  time_t start, stop;
  char imdb[24], title[128], subtitle[96];
  char year[5], rating[24];
  char *description, *artwork;
  uint16_t categories[XMLTV_SLOT_CATEGORIES];
  int season, episode;
} GuideSlot;

typedef struct {
  GuideChannel *channels;
  GuideSlot *slots;
  char categories[XMLTV_MAX_CATEGORIES][48];
  size_t channel_count, slot_count, category_count;
  time_t first_start, last_stop;
} XmltvGuide;

typedef struct XmltvParser XmltvParser;

XmltvParser *xmltv_parse_new(time_t now);
int xmltv_parse_feed(XmltvParser *parser, const unsigned char *data, size_t size);
XmltvGuide *xmltv_parse_finish(XmltvParser *parser, int complete);
void xmltv_guide_free(XmltvGuide *guide);
const GuideSlot *xmltv_guide_channel_slots(const XmltvGuide *guide, uint64_t channel, size_t *count);
const GuideSlot *xmltv_guide_now(const XmltvGuide *guide, uint64_t channel, time_t now);
int xmltv_slot_has_category(const GuideSlot *slot, uint16_t category);

#endif
