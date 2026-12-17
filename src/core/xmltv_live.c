#include "core/xmltv_live.h"
#include "core/net.h"
#include "core/store.h"
#include "platform/plat.h"
#include "screens/player.h"

#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#define PREFIX "xmltv:"
#define URL_CAPACITY 1024
#define GUIDE_REFRESH 300
#define RETRY_DELAY 15

typedef struct {
  char url[URL_CAPACITY];
  XmltvGuide *guide;
} Fetch;

typedef struct {
  XmltvParser *parser;
  unsigned char first[2];
  size_t first_bytes;
  z_stream gzip;
  int compressed, initialized, ended, failed;
} Download;

static pthread_mutex_t fetch_mutex = PTHREAD_MUTEX_INITIALIZER;
static Fetch *finished;
static int fetching;
static char configured[URL_CAPACITY];
static XmltvGuide *guide;
static unsigned revision;
static time_t fetch_at;

static struct {
  Item channel;
  uint64_t key;
  GuideSlot slot;
  Stream *sources;
  int count, next, ready;
  unsigned generation;
  time_t check_at;
} tune;

const char *xmltv_live_url(void) { return store_get("xmltvGuideUrl", ""); }

int xmltv_live_set_url(const char *url) {
  if (strlen(url) >= URL_CAPACITY || strpbrk(url, " \r\n\t")) return 0;
  if (*url) {
    size_t prefix = !strncmp(url, "https://", 8) ? 8 : !strncmp(url, "http://", 7) ? 7 : 0;
    if (!prefix || !url[prefix] || strchr("/?#", url[prefix])) return 0;
  }
  store_set("xmltvGuideUrl", url);
  return 1;
}

unsigned xmltv_live_revision(void) { return revision; }

uint64_t xmltv_live_channel_key(const char *id) {
  if (!id || strncmp(id, PREFIX, sizeof PREFIX - 1)) return 0;
  const char *key = id + sizeof PREFIX - 1;
  if (strlen(key) != 16 || strspn(key, "0123456789abcdef") != 16) return 0;
  return strtoull(key, NULL, 16);
}

int xmltv_live_channel(const char *id) { return xmltv_live_channel_key(id) != 0; }

const XmltvGuide *xmltv_live_guide(void) {
  return !strcmp(xmltv_live_url(), configured) ? guide : NULL;
}

void xmltv_live_catalog(ItemList *items) {
  memset(items, 0, sizeof *items);
  if (!guide || strcmp(xmltv_live_url(), configured) || !guide->channel_count) return;
  items->items = calloc(guide->channel_count, sizeof *items->items);
  if (!items->items) return;
  for (size_t i = 0; i < guide->channel_count; i++) {
    const GuideChannel *channel = &guide->channels[i];
    Item *item = &items->items[items->n++];
    snprintf(item->id, sizeof item->id, PREFIX "%016" PRIx64, channel->key);
    snprintf(item->type, sizeof item->type, "tv");
    snprintf(item->name, sizeof item->name, "%s", channel->name);
    snprintf(item->poster, sizeof item->poster, "%s", channel->icon);
  }
  items->total = items->n;
}

static int decompress(Download *download, const unsigned char *data, size_t len) {
  if (download->ended) return len == 0;
  z_stream *stream = &download->gzip;
  stream->next_in = (Bytef *)data;
  stream->avail_in = (uInt)len;
  unsigned char buffer[8192];
  do {
    stream->next_out = buffer;
    stream->avail_out = sizeof buffer;
    int result = inflate(stream, Z_NO_FLUSH);
    if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) return 0;
    if (!xmltv_parse_feed(download->parser, buffer, sizeof buffer - stream->avail_out)) return 0;
    if (result == Z_STREAM_END) {
      download->ended = 1;
      return stream->avail_in == 0;
    }
    if (result == Z_BUF_ERROR) return stream->avail_in == 0;
  } while (stream->avail_in || !stream->avail_out);
  return 1;
}

static int receive(const unsigned char *data, size_t len, void *ud) {
  Download *download = ud;
  if (!len) return 1;
  if (!download->initialized) {
    while (len && download->first_bytes < sizeof download->first) {
      download->first[download->first_bytes++] = *data++;
      len--;
    }
    if (download->first_bytes < sizeof download->first) return 1;
    download->initialized = 1;
    download->compressed = download->first[0] == 0x1f && download->first[1] == 0x8b;
    if (download->compressed && inflateInit2(&download->gzip, MAX_WBITS + 16) != Z_OK) {
      download->failed = 1;
      return 0;
    }
    if (download->compressed) {
      if (!decompress(download, download->first, sizeof download->first)) return 0;
    } else if (!xmltv_parse_feed(download->parser, download->first, sizeof download->first)) {
      return 0;
    }
  }
  if (download->compressed) return decompress(download, data, len);
  return xmltv_parse_feed(download->parser, data, len);
}

static void *fetch_guide(void *data) {
  plat_thread_background(5);
  Fetch *request = data;
  Download download = { .parser = xmltv_parse_new(time(NULL)) };
  if (download.parser) {
    int status = net_stream_sync(request->url, 45000, receive, &download);
    int complete = status == 200 && (!download.compressed || download.ended);
    if (download.compressed && !download.failed) inflateEnd(&download.gzip);
    request->guide = xmltv_parse_finish(download.parser, complete);
  }
  pthread_mutex_lock(&fetch_mutex);
  finished = request;
  pthread_mutex_unlock(&fetch_mutex);
  return NULL;
}

static void refresh_guide(time_t now) {
  const char *url = xmltv_live_url();
  if (strcmp(url, configured)) {
    snprintf(configured, sizeof configured, "%s", url);
    xmltv_guide_free(guide);
    guide = NULL;
    fetch_at = 0;
    revision++;
  }

  if (fetching) {
    pthread_mutex_lock(&fetch_mutex);
    Fetch *request = finished;
    finished = NULL;
    pthread_mutex_unlock(&fetch_mutex);
    if (!request) return;
    fetching = 0;
    if (!strcmp(request->url, configured)) {
      fetch_at = now + (request->guide ? GUIDE_REFRESH : RETRY_DELAY);
      if (request->guide) {
        xmltv_guide_free(guide);
        guide = request->guide;
        request->guide = NULL;
        revision++;
      }
    }
    xmltv_guide_free(request->guide);
    free(request);
  }
  if (!configured[0] || now < fetch_at) return;
  Fetch *request = calloc(1, sizeof *request);
  if (!request) { fetch_at = now + RETRY_DELAY; return; }
  snprintf(request->url, sizeof request->url, "%s", configured);
  pthread_t worker;
  if (pthread_create(&worker, NULL, fetch_guide, request)) {
    fetch_at = now + RETRY_DELAY;
    free(request);
    return;
  }
  fetching = 1;
  pthread_detach(worker);
}

static int current(void *ud) {
  return (unsigned)(uintptr_t)ud == tune.generation &&
         player_scheduled_active(tune.channel.id);
}

static void clear_sources(void) {
  free(tune.sources);
  tune.sources = NULL;
  tune.count = tune.next = tune.ready = 0;
}

void xmltv_live_cancel(void) {
  tune.generation++;
  tune.channel.id[0] = 0;
  tune.key = 0;
  clear_sources();
}

static void video_id(const GuideSlot *slot, char *video, size_t capacity) {
  if (slot->episode)
    snprintf(video, capacity, "%s:%d:%d", slot->imdb, slot->season, slot->episode);
  else
    snprintf(video, capacity, "%s", slot->imdb);
}

static int play_next(time_t now) {
  if (now < tune.slot.start || now >= tune.slot.stop) return 0;
  while (tune.next < tune.count) {
    const Stream *source = &tune.sources[tune.next++];
    if (source->p2p || (strncmp(source->url, "https://", 8) &&
                        strncmp(source->url, "http://", 7))) continue;
    char video[SB_VID];
    video_id(&tune.slot, video, sizeof video);
    player_scheduled_play(source, &tune.channel, video, tune.slot.start);
    return 1;
  }
  return 0;
}

int xmltv_live_retry_source(void) {
  if (!tune.key || !player_scheduled_active(tune.channel.id) ||
      tune.next >= tune.count || time(NULL) >= tune.slot.stop) return 0;
  tune.ready = 1;
  return 1;
}

static void source_part(StreamGroup *group, int index, void *ud) {
  (void)index;
  if (!current(ud)) { free(group->items); return; }
  clear_sources();
  tune.sources = group->items;
  tune.count = group->n;
}

static void sources_done(int total, void *ud) {
  (void)total;
  if (current(ud)) tune.ready = 1;
}

static void select_slot(const GuideSlot *slot) {
  clear_sources();
  tune.generation++;
  tune.slot = slot ? *slot : (GuideSlot){0};
  /* The artwork and description belong to the guide, which can be replaced during playback. */
  tune.slot.artwork = tune.slot.description = NULL;
  player_scheduled_wait(&tune.channel);
  if (!slot) {
    player_status(guide ? "Waiting for the next scheduled program" : "Waiting for the XMLTV guide");
    return;
  }
  if (!slot->imdb[0]) {
    player_status("This program has no IMDb match. Waiting for the next program");
    return;
  }
  char video[SB_VID];
  const char *type = slot->episode ? "series" : "movie";
  video_id(slot, video, sizeof video);
  int addon = sb_aiostreams_index(type, video);
  if (addon < 0) {
    player_status("Enable AIOStreams in this Stremio profile");
    return;
  }
  player_status("Finding an AIOStreams source");
  sb_streams_one(type, video, addon, source_part, sources_done, (void *)(uintptr_t)tune.generation);
}

void xmltv_live_start(const Item *channel) {
  xmltv_live_cancel();
  tune.channel = *channel;
  tune.key = xmltv_live_channel_key(channel->id);
  time_t now = time(NULL);
  tune.check_at = now;
  select_slot(xmltv_guide_now(guide, tune.key, now));
}

void xmltv_live_tick(void) {
  time_t now = time(NULL);
  unsigned before = revision;
  refresh_guide(now);
  if (!tune.key) return;
  if (!configured[0] || !player_scheduled_active(tune.channel.id)) {
    xmltv_live_cancel();
    return;
  }
  if (now >= tune.check_at || before != revision) {
    const GuideSlot *slot = xmltv_guide_now(guide, tune.key, now);
    if (slot ? slot->start != tune.slot.start || slot->season != tune.slot.season ||
               slot->episode != tune.slot.episode || strcmp(slot->imdb, tune.slot.imdb)
             : tune.slot.stop != 0)
      select_slot(slot);
    else if (slot) tune.slot.stop = slot->stop;
    tune.check_at = now + 5;
    if (slot && tune.check_at > slot->stop) tune.check_at = slot->stop;
  }
  if (tune.ready) {
    tune.ready = 0;
    if (!play_next(now)) {
      player_scheduled_wait(&tune.channel);
      player_status("No playable AIOStreams source. Waiting for the next program");
    }
  }
}
