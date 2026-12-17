#include <assert.h>

#define clock_gettime fake_clock_gettime
#include "core/tunarr.c"
#undef clock_gettime

static double clock_time = 1100;
static int open, lookups, selections, plays;
static Item channel;
static char expected_video[SB_VID];
static char last_source[SB_URL_MAX];
static double last_start;
static NetCb pending;
static void *context;

int fake_clock_gettime(clockid_t kind, struct timespec *now) {
  assert(kind == CLOCK_REALTIME);
  now->tv_sec = (time_t)clock_time;
  now->tv_nsec = 0;
  return 0;
}
const char *plat_asset_dir(void) { return "."; }
cJSON *net_json(const unsigned char *body) { return cJSON_Parse((const char *)body); }
void net_json_free(cJSON *json) { cJSON_Delete(json); }
unsigned net_get(const char *url, NetCb callback, void *ud) {
  assert(strstr(url, "/api/channels"));
  pending = callback;
  context = ud;
  return 1;
}
unsigned net_get_first(const char *url, NetCb callback, void *ud) {
  assert(strstr(url, "/api/channels/9fca4d2d-d878-458c-8fbd-25c3fa3fc9f2/now_playing"));
  lookups++;
  return net_get(url, callback, ud);
}
int player_scheduled_active(const char *id) {
  return open && !strcmp(id, channel.id);
}
void player_scheduled_wait(const Item *it) {
  assert(!strcmp(it->id, channel.id));
  open = 1;
}
void player_status(const char *status) { assert(*status); }
void player_scheduled_play(const Stream *source, const Item *it, const char *video, double start) {
  assert(open && !strcmp(channel.id, it->id));
  assert(!strcmp(video, expected_video));
  snprintf(last_source, sizeof last_source, "%s", source->url);
  last_start = start;
  plays++;
}
int sb_aiostreams_index(const char *type, const char *video) {
  if (!strcmp(expected_video, "tt0096697:8:2")) assert(!strcmp(type, "series"));
  else assert(!strcmp(type, "movie"));
  assert(!strcmp(video, expected_video));
  return 3;
}
unsigned sb_streams_one(const char *type, const char *video, int index,
                        StreamPartCb part, StreamDoneCb done, void *ud) {
  (void)type;
  assert(index == 3 && !strcmp(video, expected_video));
  selections++;
  StreamGroup results = {0};
  results.n = 3;
  results.items = calloc(3, sizeof *results.items);
  assert(results.items);
  results.items[0].p2p = 1;
  snprintf(results.items[0].url, sizeof results.items[0].url, "p2p://hash");
  snprintf(results.items[1].url, sizeof results.items[1].url, "https://media.example/first");
  snprintf(results.items[2].url, sizeof results.items[2].url, "https://media.example/second");
  part(&results, index, ud);
  done(results.n, ud);
  return 1;
}
static void respond(const char *json) {
  assert(pending);
  NetCb callback = pending;
  pending = NULL;
  callback(200, (const unsigned char *)json, strlen(json), context);
}
static void got_catalog(ItemList *items, int cached, void *ud) {
  (void)ud;
  assert(!cached && items->n == 1);
  assert(!strcmp(items->items[0].id, channel.id));
  assert(!strcmp(items->items[0].type, "tv"));
  free(items->items);
  free(items);
}

static void check_capture(const char *file) {
  FILE *input = fopen(file, "r");
  assert(input);
  char sample[65536];
  size_t n = fread(sample, 1, sizeof sample - 1, input);
  assert(feof(input));
  sample[n] = 0;
  fclose(input);
  cJSON *json = cJSON_Parse(sample);
  assert(json);
  Slot parsed = read_slot(json);
  assert(!strcmp(parsed.type, "series") && strstr(parsed.video, "tt0096697:"));
  assert(parsed.stop > parsed.start);
  cJSON_Delete(json);
}

int main(int argc, char **argv) {
  snprintf(channel.id, sizeof channel.id, "tunarr:9fca4d2d-d878-458c-8fbd-25c3fa3fc9f2");
  assert(tunarr_channel(channel.id));
  assert(!tunarr_channel("tunarr:../"));
  tunarr_catalog(got_catalog, NULL);
  respond("[{\"id\":\"9fca4d2d-d878-458c-8fbd-25c3fa3fc9f2\",\"name\":\"Simpsons\"},"
          "{\"id\":\"348f51c1-3ecf-47fe-a383-dcb8a98dae63\",\"stealth\":true}]");
  strcpy(expected_video, "tt0096697:8:2");
  tunarr_start(&channel);
  respond("{\"type\":\"content\",\"start\":1000000,\"stop\":1200000,"
          "\"program\":{\"type\":\"episode\",\"show\":{\"identifiers\":["
          "{\"type\":\"imdb\",\"id\":\"tt0096697\"}]},\"season\":{\"index\":8},\"episodeNumber\":2}}");
  tunarr_tick();
  assert(plays == 1 && last_start == 1000 && strstr(last_source, "/first"));
  assert(tunarr_retry_source());
  tunarr_tick();
  assert(plays == 2 && strstr(last_source, "/second"));
  assert(!tunarr_retry_source());
  clock_time = 1200;
  tunarr_tick();
  assert(lookups == 2);
  respond("{\"type\":\"flex\",\"start\":1200000,\"stop\":1250000}");
  assert(selections == 1);
  clock_time = 1250;
  tunarr_tick();
  assert(lookups == 3);
  strcpy(expected_video, "tt1234567");
  respond("{\"type\":\"content\",\"start\":1250000,\"stop\":1450000,"
          "\"program\":{\"type\":\"movie\",\"identifiers\":[{\"type\":\"imdb\",\"id\":\"tt1234567\"}]}}");
  tunarr_tick();
  assert(plays == 3 && selections == 2 && last_start == 1250);
  clock_time = 1450;
  tunarr_tick();
  assert(lookups == 4);
  open = 0;
  tunarr_tick();
  respond("{}");
  assert(!tune.channel.id[0] && selections == 2 && plays == 3);
  if (argc > 1) check_capture(argv[1]);
  puts("Tunarr catalog, tune-in, ranked fallback, filler, schedule change and cancellation passed");
}
