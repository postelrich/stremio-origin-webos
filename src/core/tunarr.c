#include "core/tunarr.h"
#include "core/json.h"
#include "core/net.h"
#include "platform/plat.h"
#include "screens/player.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define PREFIX "tunarr:"
#define MAX_CHANNELS 1000

typedef struct {
  double start, stop;
  char type[16], video[SB_VID];
} Slot;

static struct {
  Item channel;
  Slot slot;
  Stream *sources;
  int count, next, looking;
  double refresh;
  unsigned generation;
} tune;

static double wall_now(void) {
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  return now.tv_sec + now.tv_nsec / 1e9;
}

const char *tunarr_base(void) {
  static char base[512];
  static int read;
  if (!read) {
    read = 1;
    char file[1024];
    snprintf(file, sizeof file, "%s/tunarr-url.txt", plat_asset_dir());
    FILE *input = fopen(file, "r");
    if (input) {
      if (fgets(base, sizeof base, input)) {
        size_t n = strcspn(base, "\r\n");
        while (n && base[n - 1] == '/') n--;
        base[n] = 0;
      }
      fclose(input);
    }
    if (strncmp(base, "https://", 8) && strncmp(base, "http://", 7)) base[0] = 0;
  }
  return base;
}

static int valid_uuid(const char *uuid) {
  if (strlen(uuid) != 36) return 0;
  for (size_t i = 0; i < 36; i++) {
    char c = uuid[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return 0;
    } else if (!strchr("0123456789abcdefABCDEF", c)) return 0;
  }
  return 1;
}

int tunarr_channel(const char *id) {
  return id && !strncmp(id, PREFIX, sizeof PREFIX - 1) &&
         valid_uuid(id + sizeof PREFIX - 1);
}

typedef struct {
  TunarrCatalogCb callback;
  void *ud;
} CatalogRequest;

static void channels_received(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  CatalogRequest *request = ud;
  cJSON *json = status == 200 ? net_json(body) : NULL;
  ItemList *items = NULL;
  if (cJSON_IsArray(json)) {
    int capacity = cJSON_GetArraySize(json);
    if (capacity > MAX_CHANNELS) capacity = MAX_CHANNELS;
    items = calloc(1, sizeof *items);
    if (items && capacity) items->items = calloc((size_t)capacity, sizeof *items->items);
    if (items && (!capacity || items->items)) {
      const cJSON *channel;
      cJSON_ArrayForEach(channel, json) {
        if (items->n >= capacity) break;
        const char *id = js_str(channel, "id", "");
        if (!valid_uuid(id) || js_bool(channel, "stealth", 0)) continue;
        Item *item = &items->items[items->n++];
        snprintf(item->id, sizeof item->id, PREFIX "%s", id);
        snprintf(item->type, sizeof item->type, "tv");
        snprintf(item->name, sizeof item->name, "%s", js_str(channel, "name", "Tunarr"));
        const char *icon = js_str(js_obj(channel, "icon"), "path", "");
        if (!strncmp(icon, "https://", 8) || !strncmp(icon, "http://", 7))
          snprintf(item->poster, sizeof item->poster, "%s", icon);
        else if (*icon == '/' && icon[1] != '/')
          snprintf(item->poster, sizeof item->poster, "%s%s", tunarr_base(), icon);
      }
      items->total = items->n ? items->n : -2;
    } else {
      free(items);
      items = NULL;
    }
  }
  request->callback(items, 0, request->ud);
  net_json_free(json);
  free(request);
}

void tunarr_catalog(TunarrCatalogCb callback, void *ud) {
  CatalogRequest *request = malloc(sizeof *request);
  if (!request) return;
  *request = (CatalogRequest){callback, ud};
  char url[540];
  snprintf(url, sizeof url, "%s/api/channels", tunarr_base());
  if (!net_get(url, channels_received, request)) free(request);
}

static const char *imdb_id(const cJSON *item) {
  const cJSON *id;
  cJSON_ArrayForEach(id, js_arr(item, "identifiers")) {
    const char *value = js_str(id, "id", "");
    if (!strcmp(js_str(id, "type", ""), "imdb") && !strncmp(value, "tt", 2) &&
        value[2] && strlen(value) < 32 && strspn(value + 2, "0123456789") == strlen(value + 2))
      return value;
  }
  return NULL;
}

static Slot read_slot(const cJSON *json) {
  Slot slot = {0};
  if (js_bool(json, "isPaused", 0)) return slot;
  double start = js_num(json, "start", 0) / 1000;
  double stop = js_num(json, "stop", 0) / 1000;
  if (!isfinite(start) || !isfinite(stop) || start <= 0 || stop <= start) return slot;
  slot.start = start;
  slot.stop = stop;
  if (strcmp(js_str(json, "type", ""), "content")) return slot;

  const cJSON *program = js_obj(json, "program");
  const char *type = js_str(program, "type", "");
  if (!strcmp(type, "movie")) {
    const char *id = imdb_id(program);
    if (id) {
      snprintf(slot.type, sizeof slot.type, "movie");
      snprintf(slot.video, sizeof slot.video, "%s", id);
    }
  } else if (!strcmp(type, "episode")) {
    const char *id = imdb_id(js_obj(program, "show"));
    double season = js_num(js_obj(program, "season"), "index", -1);
    double episode = js_num(program, "episodeNumber", -1);
    if (id && season >= 0 && season <= 9999 && season == floor(season) &&
        episode >= 1 && episode <= 9999 && episode == floor(episode)) {
      snprintf(slot.type, sizeof slot.type, "series");
      snprintf(slot.video, sizeof slot.video, "%s:%d:%d", id, (int)season, (int)episode);
    }
  }
  return slot;
}

static int current(void *ud) {
  return (unsigned)(uintptr_t)ud == tune.generation &&
         player_scheduled_active(tune.channel.id);
}

static void *token(void) { return (void *)(uintptr_t)tune.generation; }

static void clear_sources(void) {
  free(tune.sources);
  tune.sources = NULL;
  tune.count = tune.next = 0;
}

void tunarr_cancel(void) {
  tune.generation++;
  tune.channel.id[0] = 0;
  tune.looking = 0;
  clear_sources();
}

static int play_next(void) {
  double now = wall_now();
  if (now < tune.slot.start || now >= tune.slot.stop) return 0;
  while (tune.next < tune.count) {
    const Stream *source = &tune.sources[tune.next++];
    if (source->p2p || (strncmp(source->url, "https://", 8) &&
                        strncmp(source->url, "http://", 7))) continue;
    player_scheduled_play(source, &tune.channel, tune.slot.video, tune.slot.start);
    return 1;
  }
  return 0;
}

int tunarr_retry_source(void) {
  if (!tune.channel.id[0] || !player_scheduled_active(tune.channel.id)) return 0;
  /* Let the current player callback return before changing its source. */
  if (tune.next >= tune.count || wall_now() >= tune.slot.stop) return 0;
  tune.looking = 2;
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
  if (!current(ud)) return;
  tune.looking = 2;
}

static void slot_received(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!current(ud)) return;
  tune.looking = 0;
  cJSON *json = status == 200 ? net_json(body) : NULL;
  tune.slot = read_slot(json);
  net_json_free(json);
  double now = wall_now();
  if (tune.slot.stop <= now || tune.slot.start > now) {
    tune.refresh = now + 2;
    player_status(status == 200 ? "Waiting for Tunarr's next program" : "Waiting for the Tunarr server");
    return;
  }
  tune.refresh = tune.slot.stop;
  if (!tune.slot.video[0]) {
    player_status("Waiting for the next movie or episode");
    return;
  }
  int addon = sb_aiostreams_index(tune.slot.type, tune.slot.video);
  if (addon < 0) {
    player_status("Enable AIOStreams in this Stremio profile");
    return;
  }
  tune.looking = 1;
  player_status("Finding an AIOStreams source");
  sb_streams_one(tune.slot.type, tune.slot.video, addon, source_part, sources_done, ud);
}

static void lookup(void) {
  clear_sources();
  tune.generation++;
  tune.slot = (Slot){0};
  tune.looking = 1;
  player_scheduled_wait(&tune.channel);
  char url[640];
  snprintf(url, sizeof url, "%s/api/channels/%s/now_playing",
           tunarr_base(), tune.channel.id + sizeof PREFIX - 1);
  if (!net_get_first(url, slot_received, token())) {
    tune.looking = 0;
    tune.refresh = wall_now() + 2;
  }
}

void tunarr_start(const Item *channel) {
  tunarr_cancel();
  tune.channel = *channel;
  lookup();
}

void tunarr_tick(void) {
  if (!tune.channel.id[0]) return;
  if (!player_scheduled_active(tune.channel.id)) { tunarr_cancel(); return; }
  double now = wall_now();
  if ((tune.slot.stop > 0 && now >= tune.slot.stop) ||
      (!tune.looking && now >= tune.refresh)) {
    lookup();
  } else if (tune.looking == 2) {
    tune.looking = 0;
    if (!play_next()) {
      player_scheduled_wait(&tune.channel);
      player_status("No playable AIOStreams source. Waiting for the next program");
    }
  }
}
