#ifndef SB_XMLTV_GUIDE_H
#define SB_XMLTV_GUIDE_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef struct {
  uint64_t key;
  char name[96], icon[300];
} GuideChannel;

typedef struct {
  uint64_t channel;
  time_t start, stop;
  char imdb[24], title[128], subtitle[96];
  int season, episode;
} GuideSlot;

typedef struct {
  GuideChannel *channels;
  GuideSlot *slots;
  size_t channel_count, slot_count;
  time_t first_start, last_stop;
} XmltvGuide;

typedef struct XmltvParser XmltvParser;

XmltvParser *xmltv_parse_new(time_t now);
int xmltv_parse_feed(XmltvParser *parser, const unsigned char *data, size_t size);
XmltvGuide *xmltv_parse_finish(XmltvParser *parser, int complete);
void xmltv_guide_free(XmltvGuide *guide);
const GuideSlot *xmltv_guide_channel_slots(const XmltvGuide *guide, uint64_t channel, size_t *count);
const GuideSlot *xmltv_guide_now(const XmltvGuide *guide, uint64_t channel, time_t now);

#endif
