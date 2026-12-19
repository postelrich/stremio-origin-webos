#include <assert.h>

#define time test_time
#include "core/xmltv_live.c"
#include "screens/liveguide.c"
#undef time

static const char xml[] =
  "<?xml version=\"1.0\"?><!DOCTYPE tv SYSTEM \"xmltv.dtd\">"
  "<tv><channel id=\"example.2\"><display-name>10 Other channel</display-name></channel>"
  "<channel id=\"example.1\"><display-name>Example &amp; Co.</display-name><display-name>2</display-name></channel>"
  "<programme channel=\"example.2\" start=\"20261219010000 +0000\" stop=\"20261219020000 +0000\">"
  "<title>Tomorrow show</title><category>Comedy</category></programme>"
  "<programme channel=\"example.1\" start=\"20261218013000 +0000\" stop=\"20261218030000 +0000\">"
  "<title>Example movie</title><category>Movie</category><url>https://www.imdb.com/title/tt7654321/</url></programme>"
  "<programme channel=\"example.1\" start=\"20261217200000 -0500\" stop=\"20261217203000 -0500\">"
  "<title>Example show</title><sub-title>Episode</sub-title>"
  "<desc>An episode &amp; its description.</desc><date>20200101</date><category>Comedy</category><category>comedy</category><category>Drama</category>"
  "<icon src=\"https://art.example/feed.jpg\"/><rating><value>TV-PG</value></rating>"
  "<url system=\"imdb\">https://www.imdb.com/title/tt1234567/</url>"
  "<episode-num system=\"xmltv_ns\">0/2.3/22.</episode-num></programme>"
  "<programme channel=\"example.1\" start=\"20261218003000 +0000\" stop=\"20261218010000 +0000\">"
  "<title>Past programme</title></programme></tv>";
static const time_t first_start = 1797555600;
static time_t now;
static int open, plays, requests, waits, defer_lookup;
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
  waits++;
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
typedef struct { StreamPartCb part; StreamDoneCb done; void *ud; } Lookup;
static Lookup deferred;

static void finish_lookup(Lookup lookup, int playable) {
  StreamGroup group = {0};
  group.n = playable ? 2 : 1;
  group.items = calloc(group.n, sizeof *group.items);
  assert(group.items);
  group.items[0].p2p = 1;
  strcpy(group.items[0].url, "p2p://example");
  if (playable) strcpy(group.items[1].url, "https://source.example/video.mp4");
  lookup.part(&group, 1, lookup.ud);
  lookup.done(group.n, lookup.ud);
}

unsigned sb_streams_one(const char *type, const char *video, int index,
                        StreamPartCb part, StreamDoneCb done, void *ud) {
  assert(index == 1 && !strcmp(video, expected_video));
  requests++;
  Lookup lookup = {part, done, ud};
  if (defer_lookup) deferred = lookup;
  else finish_lookup(lookup, 1);
  return 1;
}

/* The guide's draw path uses Origin's native UI. Keep the host test independent of GL. */
uint32_t ACC, ACC2, ACC_FG;
const char *T(const char *text) { return text; }
void sound_focus(void) {}
double app_now(void) { return 0; }
static cJSON *test_meta;
cJSON *sb_meta_cached(const char *type, const char *id) { return test_meta; }
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud) { cb(NULL, ud); }
void sb_fill_item(Item *item, const cJSON *meta, const char *type) {}
const char *sb_bg_small(const Item *item, char *url, size_t cap) { return "https://art.example/show.jpg"; }
const char *sb_poster_of(const Item *item, char *url, size_t cap) { return "https://art.example/poster.jpg"; }
static int episode_available = 1, feed_available = 1;
GLuint img_get_shaped(const char *url, int w, int h, float radius, int fit) {
  if (strstr(url, "/episode.jpg")) return episode_available ? 1 : 0;
  if (strstr(url, "/feed.jpg")) return feed_available ? 2 : 0;
  if (strstr(url, "/show.jpg")) return 3;
  return 0;
}
int ph_picture(GLuint tex, float x, float y, float w, float h, float r, uint32_t tint) { return tex != 0; }
void ph_surface(float x, float y, float w, float h, float r) {}
int text_draw_wrapped(const char *text, float x, float y, float maxW, int maxLines, int px, int weight,
                      uint32_t color, float tracking, int align, float line_height) { return 0; }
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
  assert(!strcmp(slots[1].description, "An episode & its description."));
  assert(!strcmp(slots[1].artwork, "https://art.example/feed.jpg"));
  assert(!strcmp(slots[1].rating, "TV-PG") && !strcmp(slots[1].year, "2020"));
  assert(slots[1].categories[0] && slots[1].categories[1] && !slots[1].categories[2]);
  assert(guide->category_count == 3);
  test_meta = cJSON_Parse("{\"videos\":[{\"id\":\"tt1234567:1:4\",\"thumbnail\":\"https://art.example/episode.jpg\"}]}");
  assert(test_meta);
  const cJSON *episode = programme_episode(&slots[1], test_meta);
  assert(episode && programme_art(&slots[1], test_meta, episode) == 1);
  episode_available = 0;
  assert(programme_art(&slots[1], test_meta, episode) == 2);
  feed_available = 0;
  assert(programme_art(&slots[1], test_meta, episode) == 3);
  cJSON_Delete(test_meta);
  test_meta = NULL;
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
  assert(liveguide_key(K_UP) && G.filter_focus);
  assert(liveguide_key(K_OK) && G.menu_open);
  assert(liveguide_key(K_DOWN) && liveguide_key(K_OK));
  assert(G.row_count == 1 && G.channel == first && !strcmp(G.category, "Comedy"));
  assert(liveguide_key(K_DOWN) && !G.filter_focus);
  assert(liveguide_key(K_CH_UP) && G.row_count == 1 && G.channel == second);
  assert(liveguide_key(K_RED) && G.menu_open);
  assert(liveguide_key(K_BACK) && !G.menu_open && liveguide_on());
  assert(liveguide_key(K_RED) && liveguide_key(K_UP) && liveguide_key(K_OK));
  assert(!G.filter && G.row_count == 2);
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

static void check_proxy_categories(void) {
  static const char proxy_xml[] =
    "<tv generator-info-name=\"Tunarr XMLTV proxy\">"
    "<channel id=\"movie\"><display-name>1 Movies</display-name></channel>"
    "<channel id=\"series\"><display-name>2 Series</display-name></channel>"
    "<channel id=\"kids\"><display-name>3 Kids</display-name></channel>"
    "<programme channel=\"movie\" start=\"20261218010000 +0000\" stop=\"20261218013000 +0000\">"
    "<category>Action</category><category>movie</category><keyword>origin:category:movie</keyword></programme>"
    "<programme channel=\"series\" start=\"20261218010000 +0000\" stop=\"20261218013000 +0000\">"
    "<category>Kids</category><category>Comedy</category><keyword>cartoon</keyword></programme>"
    "<programme channel=\"kids\" start=\"20261218010000 +0000\" stop=\"20261218013000 +0000\">"
    "<category>Kids</category><category>Animation</category><keyword>origin:category:kids</keyword></programme>"
    "</tv>";
  XmltvParser *parser = xmltv_parse_new(now);
  assert(parser && xmltv_parse_feed(parser, (const unsigned char *)proxy_xml, sizeof proxy_xml - 1));
  XmltvGuide *proxy = xmltv_parse_finish(parser, 1);
  assert(proxy && proxy->category_count == 2);
  assert(!strcmp(proxy->categories[0], "movie") && !strcmp(proxy->categories[1], "kids"));
  const GuideSlot *movie = xmltv_guide_now(proxy, proxy->channels[0].key, now);
  const GuideSlot *series = xmltv_guide_now(proxy, proxy->channels[1].key, now);
  const GuideSlot *kids = xmltv_guide_now(proxy, proxy->channels[2].key, now);
  assert(movie && movie->categories[0] == 1 && !movie->categories[1]);
  assert(series && !series->categories[0]);
  assert(kids && kids->categories[0] == 2 && !kids->categories[1]);
  xmltv_guide_free(proxy);
}

static void start_playback(const Item *channel, time_t cutover) {
  now = cutover - SOURCE_LOOKAHEAD - 1;
  expected_video = "tt1234567:1:4";
  expected_start = first_start;
  requests = plays = waits = defer_lookup = 0;
  xmltv_live_start(channel);
  assert(requests == 1 && plays == 0 && waits == 1);
  xmltv_live_tick();
  assert(requests == 1 && plays == 1);
  expected_video = "tt7654321";
  expected_start = cutover;
}

static void check_cutover(const Item *channel, GuideSlot *next) {
  time_t cutover = next->start;
  start_playback(channel, cutover);
  now++;
  xmltv_live_tick();
  assert(requests == 2 && plays == 1 && waits == 1);
  now = cutover - 1;
  xmltv_live_tick();
  assert(requests == 2 && plays == 1 && waits == 1);
  now = cutover;
  xmltv_live_tick();
  assert(requests == 2 && plays == 2 && waits == 1);

  /* A request still running at cutover is reused when its answer arrives. */
  start_playback(channel, cutover);
  defer_lookup = 1;
  now++;
  xmltv_live_tick();
  now = cutover;
  xmltv_live_tick();
  assert(requests == 2 && plays == 1 && waits == 2);
  finish_lookup(deferred, 1);
  xmltv_live_tick();
  assert(requests == 2 && plays == 2);

  /* An empty or unusable early result gets a normal lookup at cutover. */
  start_playback(channel, cutover);
  defer_lookup = 1;
  now++;
  xmltv_live_tick();
  finish_lookup(deferred, 0);
  defer_lookup = 0;
  now = cutover;
  xmltv_live_tick();
  assert(requests == 3 && plays == 2);

  /* A changed listing invalidates the earlier answer, even if it arrives after the new one. */
  start_playback(channel, cutover);
  defer_lookup = 1;
  now++;
  xmltv_live_tick();
  strcpy(next->imdb, "tt7654322");
  expected_video = "tt7654322";
  now += 5;
  defer_lookup = 0;
  xmltv_live_tick();
  finish_lookup(deferred, 0);
  now = cutover;
  xmltv_live_tick();
  assert(requests == 3 && plays == 2 && waits == 1);
  strcpy(next->imdb, "tt7654321");

  start_playback(channel, cutover);
  defer_lookup = 1;
  now++;
  xmltv_live_tick();
  xmltv_live_cancel();
  finish_lookup(deferred, 1);
  assert(!tune.key && !tune.active.sources && !tune.prefetched.sources);
}

int main(void) {
  assert(xmltv_live_set_url("https://example.com/x.xml?a=2") && xmltv_live_set_url(""));
  assert(!xmltv_live_set_url("file:///etc/passwd") && !xmltv_live_set_url("http://?"));
  now = first_start + 100;
  check_proxy_categories();
  guide = parse_gzip();
  assert(guide && guide->channel_count == 2 && guide->slot_count == 4);
  assert(!strcmp(guide->channels[0].name, "Example & Co."));
  assert(!strcmp(guide->channels[0].number, "2") && !strcmp(guide->channels[1].number, "10"));
  const GuideSlot *slot = xmltv_guide_now(guide, guide->channels[0].key, now);
  assert(slot && slot->start == first_start && slot->season == 1 && slot->episode == 4);
  assert(!strcmp(slot->imdb, "tt1234567"));

  Item channel = {0};
  snprintf(channel_id, sizeof channel_id, PREFIX "%016" PRIx64, guide->channels[0].key);
  snprintf(channel.id, sizeof channel.id, "%s", channel_id);
  strcpy(configured, "https://example.com/guide.xml");
  check_guide();
  /* Keep the worker fixtures independent of the real network schedule. */
  fetch_at = slot->stop + GUIDE_REFRESH;
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, guide->channels[0].key, &count);
  assert(count == 3 && slots[2].start == slot->stop && !strcmp(slots[2].imdb, "tt7654321"));
  check_cutover(&channel, &guide->slots[(slots - guide->slots) + 2]);
  xmltv_guide_free(guide);
  puts("XMLTV guide navigation, gzip, tune-in, source prefetch and programme cutover passed");
}
