#include <assert.h>

#define time test_time
#include "core/xmltv_live.c"
#include "screens/liveguide.c"
#undef time

static const char xml[] =
  "<?xml version=\"1.0\"?><!DOCTYPE tv SYSTEM \"xmltv.dtd\">"
  "<tv><channel id=\"example.1\"><display-name>Example &amp; Co.</display-name></channel>"
  "<channel id=\"example.2\"><display-name>Other channel</display-name></channel>"
  "<programme channel=\"example.2\" start=\"20261219010000 +0000\" stop=\"20261219020000 +0000\">"
  "<title>Tomorrow show</title></programme>"
  "<programme channel=\"example.1\" start=\"20261218013000 +0000\" stop=\"20261218030000 +0000\">"
  "<title>Example movie</title><url>https://www.imdb.com/title/tt7654321/</url></programme>"
  "<programme channel=\"example.1\" start=\"20261217200000 -0500\" stop=\"20261217203000 -0500\">"
  "<title>Example show</title><sub-title>Episode</sub-title>"
  "<url system=\"imdb\">https://www.imdb.com/title/tt1234567/</url>"
  "<episode-num system=\"xmltv_ns\">0/2.3/22.</episode-num></programme>"
  "<programme channel=\"example.1\" start=\"20261218003000 +0000\" stop=\"20261218010000 +0000\">"
  "<title>Past programme</title></programme></tv>";
static const time_t first_start = 1797555600;
static time_t now;
static int open, plays, requests;
static char channel_id[SB_ID];
static const char *expected_video;
static time_t expected_start;

time_t test_time(time_t *out) { if (out) *out = now; return now; }
const char *store_get(const char *key, const char *def) { return "https://example.com/guide.xml"; }
void store_set(const char *key, const char *value) {}
void plat_thread_background(int nice_value) {}
int net_stream_sync(const char *url, int timeout, NetSink sink, void *data) { return 0; }
int player_scheduled_active(const char *id) { return open && !strcmp(id, channel_id); }
void player_scheduled_wait(const Item *channel) {
  assert(!strcmp(channel->id, channel_id));
  open = 1;
}
void player_status(const char *status) { assert(*status); }
void player_scheduled_play(const Stream *source, const Item *channel, const char *video, double start) {
  assert(open && !strcmp(channel->id, channel_id));
  assert(!strcmp(video, expected_video) && start == expected_start);
  assert(!strncmp(source->url, "https://", 8));
  plays++;
}
int sb_aiostreams_index(const char *type, const char *video) {
  assert(!strcmp(video, expected_video));
  assert(!strcmp(type, strchr(video, ':') ? "series" : "movie"));
  return 1;
}
unsigned sb_streams_one(const char *type, const char *video, int index,
                        StreamPartCb part, StreamDoneCb done, void *ud) {
  assert(index == 1 && !strcmp(video, expected_video));
  requests++;
  StreamGroup group = {0};
  group.n = 2;
  group.items = calloc(2, sizeof *group.items);
  assert(group.items);
  group.items[0].p2p = 1;
  strcpy(group.items[0].url, "p2p://example");
  strcpy(group.items[1].url, "https://source.example/video.mp4");
  part(&group, index, ud);
  done(group.n, ud);
  return 1;
}

/* The guide's draw path uses Origin's native UI. Keep the host test independent of GL. */
uint32_t ACC, ACC2, ACC_FG;
const char *T(const char *text) { return text; }
void sound_focus(void) {}
void app_fmt_hm(int h, int m, char *out, size_t cap) { snprintf(out, cap, "%02d:%02d", h, m); }
void gfx_rect(float x, float y, float w, float h, uint32_t color) {}
void gfx_rrect(float x, float y, float w, float h, float radius, uint32_t color) { assert(w > 0 && h > 0); }
void hit_shield(float x, float y, float w, float h) {}
void hit_act(float x, float y, float w, float h, HitFn act, int a, int b) {}
void hit_add(float x, float y, float w, float h, HitFn focus, HitFn act, int a, int b) {}
float key_hint(float x, float y, int key, const char *label, uint32_t col, int alignRight) { return 120; }
static int programme_labels;
float text_draw(const char *text, float x, float y, int px, int weight, uint32_t color,
                float tracking, float maxW, int align) {
  if (strstr(text, "Example show") || strstr(text, "Example movie")) programme_labels++;
  return 0;
}
static uint64_t watched_channel;
static void watch(uint64_t channel) { watched_channel = channel; }

static void check_guide(void) {
  assert(setenv("TZ", "UTC", 1) == 0);
  tzset();
  uint64_t first = guide->channels[0].key, second = guide->channels[1].key;
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, first, &count);
  assert(count == 3 && !strcmp(slots[0].title, "Past programme") &&
         !strcmp(slots[1].title, "Example show") && !strcmp(slots[2].title, "Example movie"));
  assert(!strcmp(slots[1].subtitle, "Episode"));
  assert(liveguide_open(first, watch));
  liveguide_draw(1);
  assert(programme_labels >= 2);
  assert(liveguide_key(K_RIGHT) && G.cursor == slots[2].start);
  assert(liveguide_key(K_LEFT) && G.cursor == slots[2].start - 1);
  assert(liveguide_key(K_GREEN) && G.cursor == now);
  assert(liveguide_key(K_DOWN) && G.channel == second);
  assert(liveguide_key(K_CH_UP) && G.cursor == now + 86400);
  assert(liveguide_key(K_CH_DOWN) && G.cursor == now);
  assert(liveguide_key(K_UP) && G.channel == first);
  assert(liveguide_key(K_OK) && watched_channel == first);
  assert(liveguide_key(K_BACK) && !liveguide_on());
}

static XmltvGuide *parse_gzip(void) {
  unsigned char encoded[2048];
  z_stream z = {0};
  assert(deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK);
  z.next_in = (Bytef *)xml;
  z.avail_in = sizeof xml - 1;
  z.next_out = encoded;
  z.avail_out = sizeof encoded;
  assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
  size_t size = z.total_out;
  assert(deflateEnd(&z) == Z_OK);
  Download download = { .parser = xmltv_parse_new(now) };
  assert(download.parser);
  for (size_t i = 0; i < size; i++) assert(receive(encoded + i, 1, &download));
  assert(download.ended);
  assert(inflateEnd(&download.gzip) == Z_OK);
  return xmltv_parse_finish(download.parser, 1);
}

int main(void) {
  assert(xmltv_live_set_url("https://example.com/x.xml?a=2") && xmltv_live_set_url(""));
  assert(!xmltv_live_set_url("file:///etc/passwd") && !xmltv_live_set_url("http://?"));
  now = first_start + 100;
  guide = parse_gzip();
  assert(guide && guide->channel_count == 2 && guide->slot_count == 4);
  assert(!strcmp(guide->channels[0].name, "Example & Co."));
  const GuideSlot *slot = xmltv_guide_now(guide, guide->channels[0].key, now);
  assert(slot && slot->start == first_start && slot->season == 1 && slot->episode == 4);
  assert(!strcmp(slot->imdb, "tt1234567"));

  Item channel = {0};
  snprintf(channel_id, sizeof channel_id, PREFIX "%016" PRIx64, guide->channels[0].key);
  snprintf(channel.id, sizeof channel.id, "%s", channel_id);
  strcpy(configured, "https://example.com/guide.xml");
  check_guide();
  expected_video = "tt1234567:1:4";
  expected_start = first_start;
  xmltv_live_start(&channel);
  assert(requests == 1 && plays == 0);
  /* Keep the worker fixtures independent of the real network schedule. */
  strcpy(configured, "https://example.com/guide.xml");
  fetch_at = now + GUIDE_REFRESH;
  xmltv_live_tick();
  assert(plays == 1);
  now = slot->stop;
  const GuideSlot *next = xmltv_guide_now(guide, guide->channels[0].key, now);
  assert(next && !next->episode && !strcmp(next->imdb, "tt7654321"));
  expected_video = "tt7654321";
  expected_start = now;
  xmltv_live_tick();
  assert(requests == 2 && plays == 2);
  xmltv_live_cancel();
  assert(!tune.key && !tune.sources);
  xmltv_guide_free(guide);
  puts("XMLTV guide navigation, gzip, timezone, episode identity, tune-in and programme boundary passed");
}
