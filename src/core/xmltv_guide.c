#include "core/xmltv_guide.h"
#include "../../third_party/yxml/yxml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define XMLTV_LIMIT (64u * 1024 * 1024)
#define SLOT_LIMIT 100000

enum {
  FIELD_NONE, FIELD_NAME, FIELD_NUMBER, FIELD_TITLE, FIELD_URL, FIELD_EPISODE,
  FIELD_SUBTITLE, FIELD_DESCRIPTION, FIELD_CATEGORY, FIELD_KEYWORD, FIELD_IMAGE, FIELD_YEAR, FIELD_RATING
};

struct XmltvParser {
  yxml_t xml;
  unsigned char stack[8192];
  XmltvGuide *guide;
  GuideChannel channel;
  GuideSlot slot;
  size_t channel_capacity, slot_capacity;
  size_t bytes;
  time_t now;
  int depth, root, proxy_categories, in_channel, in_slot, in_rating, field, subtitle;
  int ns_season, ns_episode, screen_season, screen_episode;
  int number_priority;
  char attr[1024], text[1024], system[32], description[768], artwork[512];
};

static uint64_t channel_key(const char *input) {
  if (!*input) return 0;
  uint64_t hash = UINT64_C(14695981039346656037);
  for (const unsigned char *p = (const unsigned char *)input; *p; p++)
    hash = (hash ^ *p) * UINT64_C(1099511628211);
  return hash ? hash : 1;
}

static int digits(const char *s, size_t n) {
  int value = 0;
  while (n--) {
    if (*s < '0' || *s > '9') return -1;
    value = value * 10 + *s++ - '0';
  }
  return value;
}

static time_t stamp(const char *s) {
  size_t n = strspn(s, "0123456789");
  if (n != 12 && n != 14) return 0;
  struct tm tm = {0};
  tm.tm_year = digits(s, 4) - 1900;
  tm.tm_mon = digits(s + 4, 2) - 1;
  tm.tm_mday = digits(s + 6, 2);
  tm.tm_hour = digits(s + 8, 2);
  tm.tm_min = digits(s + 10, 2);
  tm.tm_sec = n == 14 ? digits(s + 12, 2) : 0;
  if (tm.tm_year < 70 || tm.tm_mon < 0 || tm.tm_mon > 11 ||
      tm.tm_mday < 1 || tm.tm_mday > 31 || tm.tm_hour > 23 ||
      tm.tm_min > 59 || tm.tm_sec > 60) return 0;
  const char *zone = s + n;
  while (isspace((unsigned char)*zone)) zone++;
  int offset = 0;
  if (*zone == '+' || *zone == '-') {
    if (strlen(zone) < 5) return 0;
    int hours = digits(zone + 1, 2), minutes = digits(zone + 3, 2);
    if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59) return 0;
    offset = (*zone == '-' ? -1 : 1) * (hours * 3600 + minutes * 60);
    zone += 5;
    while (isspace((unsigned char)*zone)) zone++;
  }
  if (*zone && strcasecmp(zone, "UTC") && strcasecmp(zone, "GMT") && strcasecmp(zone, "Z"))
    return 0;
  time_t result = timegm(&tm);
  return result > 0 ? result - offset : 0;
}

static void append(char *buffer, size_t capacity, const char *part) {
  size_t used = strlen(buffer);
  size_t count = strnlen(part, capacity - used - 1);
  memcpy(buffer + used, part, count);
  buffer[used + count] = 0;
}

static void copy_text(char *out, size_t size, const char *text) {
  while (isspace((unsigned char)*text)) text++;
  size_t n = strlen(text);
  while (n && isspace((unsigned char)text[n - 1])) n--;
  if (n >= size) {
    n = size - 1;
    while (n && ((unsigned char)text[n] & 0xc0) == 0x80) n--;
  }
  memcpy(out, text, n);
  out[n] = 0;
}

static void channel_number(XmltvParser *p, const char *text, int priority) {
  while (isspace((unsigned char)*text)) text++;
  size_t major_len = strspn(text, "0123456789");
  if (!major_len || major_len > 9) return;
  size_t len = major_len;
  int minor = 0;
  if (text[len] == '.' || text[len] == '-') {
    size_t minor_len = strspn(text + len + 1, "0123456789");
    if (!minor_len || minor_len > 9) return;
    minor = digits(text + len + 1, minor_len);
    len += 1 + minor_len;
  }
  if (text[len] && !isspace((unsigned char)text[len])) return;
  if (!text[len] && priority == 1) priority = 2;
  if (priority <= p->number_priority) return;
  memcpy(p->channel.number, text, len);
  p->channel.number[len] = 0;
  p->channel.major = digits(text, major_len);
  p->channel.minor = minor;
  p->number_priority = priority;
}

int xmltv_slot_has_category(const GuideSlot *slot, uint16_t category) {
  for (size_t i = 0; i < XMLTV_SLOT_CATEGORIES && slot->categories[i]; i++)
    if (slot->categories[i] == category) return 1;
  return 0;
}

static void add_category(XmltvParser *p, const char *text) {
  XmltvGuide *guide = p->guide;
  char label[sizeof guide->categories[0]];
  copy_text(label, sizeof label, text);
  if (!label[0]) return;
  size_t index = 0;
  while (index < guide->category_count && strcasecmp(guide->categories[index], label)) index++;
  if (index == XMLTV_MAX_CATEGORIES || xmltv_slot_has_category(&p->slot, index + 1)) return;
  for (size_t i = 0; i < XMLTV_SLOT_CATEGORIES; i++) {
    if (p->slot.categories[i]) continue;
    if (index == guide->category_count) {
      strcpy(guide->categories[index], label);
      guide->category_count++;
    }
    p->slot.categories[i] = index + 1;
    return;
  }
}

static int web_url(const char *text) {
  return !strncmp(text, "https://", 8) || !strncmp(text, "http://", 7);
}

static void read_imdb(char *out, size_t cap, const char *text) {
  while (isspace((unsigned char)*text)) text++;
  if (!strncmp(text, "https://www.imdb.com/", 21)) text += 21;
  else if (!strncmp(text, "http://www.imdb.com/", 20)) text += 20;
  else if (!strncmp(text, "https://imdb.com/", 17)) text += 17;
  else if (!strncmp(text, "http://imdb.com/", 16)) text += 16;
  if (!strncmp(text, "title/", 6)) text += 6;
  else if (!strncmp(text, "series/", 7)) text += 7;
  if (strncmp(text, "tt", 2)) return;
  size_t n = 2 + strspn(text + 2, "0123456789");
  if (n <= 2 || n >= cap || (text[n] && !strchr("/?# \t\r\n", text[n]))) return;
  memcpy(out, text, n);
  out[n] = 0;
}

static int imdb_system(const char *value) {
  return !strcasecmp(value, "imdb") || !strcasecmp(value, "imdb.com");
}

static int episode_number(const char **p) {
  while (isspace((unsigned char)**p)) (*p)++;
  size_t n = strspn(*p, "0123456789");
  if (!n || n > 4) return -1;
  int value = digits(*p, n);
  *p += n;
  while (isspace((unsigned char)**p)) (*p)++;
  return value;
}

static int namespace_number(const char **p) {
  int value = episode_number(p);
  if (**p == '/') {
    (*p)++;
    if (episode_number(p) < 0) return -1;
  }
  return value;
}

static void episode(XmltvParser *p) {
  const char *s = p->text;
  if (!strcasecmp(p->system, "xmltv_ns")) {
    int season = namespace_number(&s);
    if (season < 0 || *s != '.') return;
    s++;
    int episode = namespace_number(&s);
    if (episode < 0 || (*s && *s != '.')) return;
    p->ns_season = season + 1;
    p->ns_episode = episode + 1;
  } else if (!strcasecmp(p->system, "onscreen")) {
    while (isspace((unsigned char)*s)) s++;
    if (*s != 's' && *s != 'S') return;
    s++;
    int season = episode_number(&s);
    if (season < 0 || (*s != 'e' && *s != 'E')) return;
    s++;
    int episode = episode_number(&s);
    if (episode < 1 || *s) return;
    p->screen_season = season;
    p->screen_episode = episode;
  } else if (imdb_system(p->system) && !p->slot.imdb[0]) {
    read_imdb(p->slot.imdb, sizeof p->slot.imdb, p->text);
  }
}

static int add_channel(XmltvParser *p) {
  XmltvGuide *guide = p->guide;
  if (!p->channel.key || !p->channel.name[0] || guide->channel_count >= XMLTV_MAX_CHANNELS)
    return 1;
  for (size_t i = 0; i < guide->channel_count; i++)
    if (guide->channels[i].key == p->channel.key) return 1;
  if (guide->channel_count == p->channel_capacity) {
    size_t capacity = p->channel_capacity ? p->channel_capacity * 2 : 32;
    GuideChannel *channels = realloc(guide->channels, capacity * sizeof *channels);
    if (!channels) return 0;
    guide->channels = channels;
    p->channel_capacity = capacity;
  }
  p->channel.feed_order = guide->channel_count;
  guide->channels[guide->channel_count++] = p->channel;
  return 1;
}

static int keep_slot(const XmltvParser *p) {
  const GuideSlot *slot = &p->slot;
  return slot->channel && slot->start && slot->stop > slot->start &&
         difftime(p->now, slot->stop) < 86400 && difftime(slot->start, p->now) <= 2 * 86400 &&
         p->guide->slot_count < SLOT_LIMIT;
}

static int add_slot(XmltvParser *p) {
  XmltvGuide *guide = p->guide;
  GuideSlot *slot = &p->slot;
  if (!keep_slot(p)) return 1;
  /* Both formats are commonly emitted. Prefer the actual season and episode
     number on screen when a provider's namespace numbers differ. */
  slot->season = p->screen_episode ? p->screen_season : p->ns_season;
  slot->episode = p->screen_episode ? p->screen_episode : p->ns_episode;
  if (p->subtitle && !slot->episode) slot->imdb[0] = 0;

  if (guide->slot_count == p->slot_capacity) {
    size_t capacity = p->slot_capacity ? p->slot_capacity * 2 : 256;
    GuideSlot *slots = realloc(guide->slots, capacity * sizeof *slots);
    if (!slots) return 0;
    guide->slots = slots;
    p->slot_capacity = capacity;
  }
  slot->description = p->description[0] ? strdup(p->description) : NULL;
  slot->artwork = p->artwork[0] ? strdup(p->artwork) : NULL;
  if (!guide->slot_count || slot->start < guide->first_start) guide->first_start = slot->start;
  if (slot->stop > guide->last_stop) guide->last_stop = slot->stop;
  guide->slots[guide->slot_count++] = *slot;
  return 1;
}

static int token(XmltvParser *p, yxml_ret_t event) {
  const char *name = p->xml.elem;
  switch (event) {
    case YXML_ELEMSTART:
      p->depth++;
      if (p->depth == 1) {
        if (strcmp(name, "tv")) return 0;
        p->root = 1;
      } else if (p->depth == 2) {
        p->in_channel = !strcmp(name, "channel");
        p->in_slot = !strcmp(name, "programme");
        p->channel = (GuideChannel){0};
        p->slot = (GuideSlot){0};
        p->number_priority = 0;
        p->description[0] = p->artwork[0] = 0;
        p->ns_season = p->ns_episode = p->screen_season = p->screen_episode = p->subtitle = 0;
      } else if (p->depth == 3) {
        p->text[0] = p->system[0] = 0;
        p->field = FIELD_NONE;
        if (p->in_slot && !keep_slot(p)) p->in_slot = 0;
        p->in_rating = p->in_slot && !strcmp(name, "rating");
        if (p->in_channel && !strcmp(name, "display-name")) p->field = FIELD_NAME;
        else if (p->in_channel && !strcmp(name, "channel-number")) p->field = FIELD_NUMBER;
        else if (p->in_slot && !strcmp(name, "title")) p->field = FIELD_TITLE;
        else if (p->in_slot && !strcmp(name, "url")) p->field = FIELD_URL;
        else if (p->in_slot && !strcmp(name, "episode-num")) p->field = FIELD_EPISODE;
        else if (p->in_slot && !strcmp(name, "sub-title")) p->field = FIELD_SUBTITLE;
        else if (p->in_slot && !strcmp(name, "desc")) p->field = FIELD_DESCRIPTION;
        else if (p->in_slot && !p->proxy_categories && !strcmp(name, "category")) p->field = FIELD_CATEGORY;
        else if (p->in_slot && p->proxy_categories && !strcmp(name, "keyword")) p->field = FIELD_KEYWORD;
        else if (p->in_slot && !strcmp(name, "image")) p->field = FIELD_IMAGE;
        else if (p->in_slot && !strcmp(name, "date")) p->field = FIELD_YEAR;
      } else if (p->depth == 4 && p->in_rating && !strcmp(name, "value")) {
        p->text[0] = 0;
        p->field = FIELD_RATING;
      }
      break;
    case YXML_ATTRSTART: p->attr[0] = 0; break;
    case YXML_ATTRVAL: append(p->attr, sizeof p->attr, p->xml.data); break;
    case YXML_ATTREND: {
      const char *attr = p->xml.attr;
      if (p->depth == 1 && !strcmp(attr, "generator-info-name")) {
        p->proxy_categories = !strcmp(p->attr, "Tunarr XMLTV proxy");
      } else if (p->depth == 2) {
        if (p->in_channel && !strcmp(attr, "id")) p->channel.key = channel_key(p->attr);
        if (p->in_channel && !strcmp(attr, "number")) channel_number(p, p->attr, 3);
        if (p->in_slot && !strcmp(attr, "channel")) p->slot.channel = channel_key(p->attr);
        if (p->in_slot && !strcmp(attr, "start")) p->slot.start = stamp(p->attr);
        if (p->in_slot && !strcmp(attr, "stop")) p->slot.stop = stamp(p->attr);
      } else if (p->depth == 3) {
        if (!strcmp(name, "icon") && !strcmp(attr, "src") && web_url(p->attr)) {
          if (p->in_channel) copy_text(p->channel.icon, sizeof p->channel.icon, p->attr);
          if (p->in_slot && !p->artwork[0]) copy_text(p->artwork, sizeof p->artwork, p->attr);
        }
        if (!strcmp(attr, "system")) copy_text(p->system, sizeof p->system, p->attr);
      }
      break;
    }
    case YXML_CONTENT:
      if ((p->depth == 3 && p->field) || (p->depth == 4 && p->field == FIELD_RATING))
        append(p->text, sizeof p->text, p->xml.data);
      break;
    case YXML_ELEMEND:
      if (p->depth == 4 && p->field == FIELD_RATING) {
        if (!p->slot.rating[0]) copy_text(p->slot.rating, sizeof p->slot.rating, p->text);
        p->field = FIELD_NONE;
      } else if (p->depth == 3) {
        if (p->field == FIELD_NAME) {
          if (!p->channel.name[0]) copy_text(p->channel.name, sizeof p->channel.name, p->text);
          channel_number(p, p->text, 1);
        } else if (p->field == FIELD_NUMBER) channel_number(p, p->text, 3);
        else if (p->field == FIELD_TITLE && !p->slot.title[0])
          copy_text(p->slot.title, sizeof p->slot.title, p->text);
        else if (p->field == FIELD_URL) {
          if (imdb_system(p->system) || strstr(p->text, "imdb.com/title/"))
            read_imdb(p->slot.imdb, sizeof p->slot.imdb, p->text);
        } else if (p->field == FIELD_EPISODE) episode(p);
        else if (p->field == FIELD_SUBTITLE && p->text[0]) {
          p->subtitle = 1;
          if (!p->slot.subtitle[0]) copy_text(p->slot.subtitle, sizeof p->slot.subtitle, p->text);
        } else if (p->field == FIELD_DESCRIPTION && !p->description[0])
          copy_text(p->description, sizeof p->description, p->text);
        else if (p->field == FIELD_CATEGORY) add_category(p, p->text);
        else if (p->field == FIELD_KEYWORD) {
          static const char prefix[] = "origin:category:";
          if (!strncmp(p->text, prefix, sizeof prefix - 1))
            add_category(p, p->text + sizeof prefix - 1);
        }
        else if (p->field == FIELD_IMAGE && !p->artwork[0] && web_url(p->text))
          copy_text(p->artwork, sizeof p->artwork, p->text);
        else if (p->field == FIELD_YEAR && strspn(p->text, "0123456789") >= 4)
          memcpy(p->slot.year, p->text, 4);
        p->field = FIELD_NONE;
      } else if (p->depth == 2 && ((p->in_channel && !add_channel(p)) ||
                                   (p->in_slot && !add_slot(p)))) return 0;
      p->depth--;
      break;
    default: break;
  }
  return 1;
}

XmltvParser *xmltv_parse_new(time_t now) {
  XmltvParser *parser = calloc(1, sizeof *parser);
  if (!parser) return NULL;
  parser->guide = calloc(1, sizeof *parser->guide);
  if (!parser->guide) { free(parser); return NULL; }
  parser->now = now;
  yxml_init(&parser->xml, parser->stack, sizeof parser->stack);
  return parser;
}

int xmltv_parse_feed(XmltvParser *parser, const unsigned char *data, size_t size) {
  if (size > XMLTV_LIMIT - parser->bytes) return 0;
  parser->bytes += size;
  for (size_t i = 0; i < size; i++) {
    yxml_ret_t result = yxml_parse(&parser->xml, data[i]);
    if (result < 0 || (result > 0 && !token(parser, result))) return 0;
  }
  return 1;
}

static int slot_order(const void *a, const void *b) {
  const GuideSlot *left = a, *right = b;
  if (left->channel != right->channel) return left->channel < right->channel ? -1 : 1;
  if (left->start != right->start) return left->start < right->start ? -1 : 1;
  if (left->stop != right->stop) return left->stop < right->stop ? -1 : 1;
  int identity = strcmp(left->imdb, right->imdb);
  if (identity) return identity;
  if (left->season != right->season) return left->season < right->season ? -1 : 1;
  if (left->episode != right->episode) return left->episode < right->episode ? -1 : 1;
  return strcmp(left->title, right->title);
}

static int channel_order(const void *a, const void *b) {
  const GuideChannel *left = a, *right = b;
  if (!!left->number[0] != !!right->number[0]) return left->number[0] ? -1 : 1;
  if (left->major != right->major) return left->major < right->major ? -1 : 1;
  if (left->minor != right->minor) return left->minor < right->minor ? -1 : 1;
  return (left->feed_order > right->feed_order) - (left->feed_order < right->feed_order);
}

XmltvGuide *xmltv_parse_finish(XmltvParser *parser, int complete) {
  XmltvGuide *guide = parser->guide;
  if (!complete || yxml_eof(&parser->xml) != YXML_OK || !parser->root) {
    xmltv_guide_free(guide);
    guide = NULL;
  } else {
    if (guide->slot_count > 1) qsort(guide->slots, guide->slot_count, sizeof *guide->slots, slot_order);
    if (guide->channel_count > 1) qsort(guide->channels, guide->channel_count, sizeof *guide->channels, channel_order);
  }
  free(parser);
  return guide;
}

void xmltv_guide_free(XmltvGuide *guide) {
  if (!guide) return;
  for (size_t i = 0; i < guide->slot_count; i++) {
    free(guide->slots[i].description);
    free(guide->slots[i].artwork);
  }
  free(guide->channels);
  free(guide->slots);
  free(guide);
}

static size_t channel_bound(const XmltvGuide *guide, uint64_t channel, int upper) {
  size_t left = 0, right = guide->slot_count;
  while (left < right) {
    size_t mid = left + (right - left) / 2;
    uint64_t key = guide->slots[mid].channel;
    if (key < channel || (upper && key == channel)) left = mid + 1;
    else right = mid;
  }
  return left;
}

const GuideSlot *xmltv_guide_channel_slots(const XmltvGuide *guide, uint64_t channel, size_t *count) {
  *count = 0;
  if (!guide || !guide->slot_count) return NULL;
  size_t first = channel_bound(guide, channel, 0);
  *count = channel_bound(guide, channel, 1) - first;
  return *count ? guide->slots + first : NULL;
}

const GuideSlot *xmltv_guide_now(const XmltvGuide *guide, uint64_t channel, time_t now) {
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, channel, &count);
  for (size_t i = count; i > 0; i--) {
    const GuideSlot *slot = &slots[i - 1];
    if (slot->start <= now && now < slot->stop) return slot;
  }
  return NULL;
}
