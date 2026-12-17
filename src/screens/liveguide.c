#include "screens/liveguide.h"
#include "core/app.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/json.h"
#include "core/xmltv_live.h"
#include "ui/gfx.h"
#include "ui/img.h"
#include "ui/sound.h"
#include "ui/text.h"
#include "ui/widgets.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define LEFT 96.0f
#define RIGHT 1824.0f
#define TIME_LEFT 422.0f
#define GRID_TOP 405.0f
#define ROW_HEIGHT 84.0f
#define VISIBLE_ROWS 6
#define FILTER_X 540.0f
#define FILTER_W 498.0f
#define MENU_ROWS 10
#define HALF_HOUR 1800
#define WINDOW (6 * HALF_HOUR)

static struct {
  void (*watch)(uint64_t);
  uint64_t channel;
  size_t selected, first;
  size_t row_count, rows[XMLTV_MAX_CHANNELS];
  size_t menu_selected, menu_first, option_count;
  uint16_t filter, options[XMLTV_MAX_CATEGORIES + 1];
  char category[48];
  int filter_focus, menu_open, rows_valid;
  unsigned revision;
  time_t rows_window;
  time_t cursor, window;
  char meta_id[24];
  int meta_series, meta_requested;
  double meta_since;
} G;

int liveguide_available(void) {
  const XmltvGuide *guide = xmltv_live_guide();
  return guide && guide->channel_count && guide->slot_count;
}

int liveguide_on(void) { return G.watch != NULL; }

void liveguide_close(void) { memset(&G, 0, sizeof G); }

static const char *category_label(const XmltvGuide *guide, uint16_t id) {
  if (!id) return T("All categories");
  const char *label = guide->categories[id - 1];
  if (!strcasecmp(label, "movie")) return T("Movies");
  if (!strcasecmp(label, "kids")) return T("Kids");
  return label;
}

static uint32_t category_color(const XmltvGuide *guide, uint16_t id) {
  static const uint32_t colors[] = {
    RGB(116, 210, 252), RGB(254, 180, 105), RGB(181, 157, 250), RGB(117, 215, 165),
    RGB(244, 145, 178), RGB(241, 215, 120), RGB(110, 210, 210), RGB(204, 173, 234)
  };
  unsigned hash = 0;
  for (const unsigned char *s = (const unsigned char *)guide->categories[id - 1]; *s; s++)
    hash = hash * 31 + (*s >= 'A' && *s <= 'Z' ? *s + ('a' - 'A') : *s);
  return colors[(hash ^ (hash >> 16)) % (sizeof colors / sizeof colors[0])];
}

static const GuideChannel *row_channel(const XmltvGuide *guide, size_t row) {
  return &guide->channels[G.rows[row]];
}

static time_t half_hour(time_t value) {
  struct tm local;
  localtime_r(&value, &local);
  return value - local.tm_min % 30 * 60 - local.tm_sec;
}

static void select_row(const XmltvGuide *guide, size_t row) {
  G.selected = row;
  G.channel = row_channel(guide, row)->key;
  if (row < G.first) G.first = row;
  if (row >= G.first + VISIBLE_ROWS) G.first = row - VISIBLE_ROWS + 1;
  size_t last_page = G.row_count > VISIBLE_ROWS ? G.row_count - VISIBLE_ROWS : 0;
  if (G.first > last_page) G.first = last_page;
}

static int channel_matches(const XmltvGuide *guide, uint64_t channel) {
  if (!G.filter) return 1;
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, channel, &count);
  for (size_t i = 0; i < count && slots[i].start < G.window + WINDOW; i++) {
    if (slots[i].stop > G.window && xmltv_slot_has_category(&slots[i], G.filter)) return 1;
  }
  return 0;
}

static void refresh_rows(const XmltvGuide *guide) {
  unsigned revision = xmltv_live_revision();
  if (G.rows_valid && G.revision == revision && G.rows_window == G.window) return;
  if (!G.option_count || G.revision != revision) {
    G.filter = 0;
    G.option_count = 1;
    for (size_t i = 0; i < guide->category_count; i++) {
      uint16_t id = i + 1;
      if (G.category[0] && !strcasecmp(G.category, guide->categories[i])) G.filter = id;
      size_t j = G.option_count++;
      while (j > 1 && strcasecmp(category_label(guide, G.options[j - 1]), category_label(guide, id)) > 0) {
        G.options[j] = G.options[j - 1];
        j--;
      }
      G.options[j] = id;
    }
    if (!G.filter) G.category[0] = 0;
    if (!guide->category_count) G.filter_focus = 0;
    G.menu_open = 0;
  }
  G.revision = revision;
  G.rows_window = G.window;
  G.rows_valid = 1;
  G.row_count = 0;
  size_t selected = 0;
  for (size_t i = 0; i < guide->channel_count; i++) {
    if (!channel_matches(guide, guide->channels[i].key)) continue;
    if (guide->channels[i].key == G.channel) selected = G.row_count;
    G.rows[G.row_count++] = i;
  }
  if (G.row_count) select_row(guide, selected);
  else G.first = G.selected = 0;
}

static void select_time(const XmltvGuide *guide, time_t value) {
  if (value < guide->first_start) value = guide->first_start;
  if (value >= guide->last_stop) value = guide->last_stop - 1;
  G.cursor = value;
  if (value < G.window || value >= G.window + WINDOW) G.window = half_hour(value);
}

static void jump_now(const XmltvGuide *guide) {
  G.window = half_hour(time(NULL));
  select_time(guide, time(NULL));
}

int liveguide_open(uint64_t channel, void (*watch)(uint64_t)) {
  if (!liveguide_available() || !watch) return 0;
  const XmltvGuide *guide = xmltv_live_guide();
  liveguide_close();
  G.watch = watch;
  G.channel = channel;
  jump_now(guide);
  refresh_rows(guide);
  return 1;
}

static void step_programme(const XmltvGuide *guide, int direction) {
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, G.channel, &count);
  const GuideSlot *active = xmltv_guide_now(guide, G.channel, G.cursor);
  if (direction > 0) {
    time_t threshold = active ? active->stop : G.cursor + 1;
    for (size_t i = 0; i < count; i++) {
      if (slots[i].start >= threshold) {
        time_t next = slots[i].start;
        select_time(guide, next > G.cursor + WINDOW ? G.cursor + HALF_HOUR : next);
        return;
      }
    }
  } else {
    time_t threshold = active ? active->start : G.cursor + 1;
    for (size_t i = count; i > 0; i--) {
      const GuideSlot *previous = &slots[i - 1];
      if (previous->start < threshold && previous->stop <= threshold) {
        time_t next = previous->stop - 1;
        select_time(guide, next < G.cursor - WINDOW ? G.cursor - HALF_HOUR : next);
        return;
      }
    }
  }
  select_time(guide, G.cursor + direction * HALF_HOUR);
}

static time_t adjacent_day(time_t value, int direction) {
  struct tm local;
  localtime_r(&value, &local);
  local.tm_mday += direction;
  local.tm_isdst = -1;
  return mktime(&local);
}

static int day_available(const XmltvGuide *guide, int direction) {
  struct tm local;
  time_t value = adjacent_day(G.cursor, direction);
  localtime_r(&value, &local);
  local.tm_hour = local.tm_min = local.tm_sec = 0;
  local.tm_isdst = -1;
  time_t start = mktime(&local);
  return start < guide->last_stop && adjacent_day(start, 1) > guide->first_start;
}

static void step_day(const XmltvGuide *guide, int direction) {
  if (!day_available(guide, direction)) return;
  time_t next = adjacent_day(G.cursor, direction);
  G.window = half_hour(next);
  select_time(guide, next);
}

static void watch_channel(void) {
  if (G.watch && G.row_count && G.channel) G.watch(G.channel);
}

static void open_filter(void) {
  G.filter_focus = G.menu_open = 1;
  G.menu_selected = 0;
  while (G.menu_selected + 1 < G.option_count && G.options[G.menu_selected] != G.filter)
    G.menu_selected++;
  G.menu_first = G.menu_selected >= MENU_ROWS ? G.menu_selected - MENU_ROWS + 1 : 0;
}

static void apply_filter(const XmltvGuide *guide, size_t selection) {
  G.filter = G.options[selection];
  snprintf(G.category, sizeof G.category, "%s", G.filter ? guide->categories[G.filter - 1] : "");
  G.menu_open = 0;
  G.filter_focus = 1;
  G.rows_valid = 0;
  refresh_rows(guide);
}

static void filter_key(const XmltvGuide *guide, int key) {
  if (key == K_OK) apply_filter(guide, G.menu_selected);
  else if (key == K_BACK || key == K_RED) G.menu_open = 0;
  else if (key == K_UP || key == K_DOWN) {
    if (key == K_UP && G.menu_selected) G.menu_selected--;
    if (key == K_DOWN && G.menu_selected + 1 < G.option_count) G.menu_selected++;
    if (G.menu_selected < G.menu_first) G.menu_first = G.menu_selected;
    if (G.menu_selected >= G.menu_first + MENU_ROWS) G.menu_first = G.menu_selected - MENU_ROWS + 1;
    sound_focus();
  }
}

int liveguide_key(int key) {
  if (!liveguide_on()) return 0;
  if (G.menu_open && key == K_BACK) {
    G.menu_open = 0;
    return 1;
  }
  if (key == K_BACK || key == K_BLUE || key == K_YELLOW) {
    liveguide_close();
    return 1;
  }
  if (!liveguide_available()) return 1;
  const XmltvGuide *guide = xmltv_live_guide();
  refresh_rows(guide);
  if (G.menu_open) {
    filter_key(guide, key);
    return 1;
  }
  switch (key) {
    case K_UP:
      if (!G.filter_focus && G.selected) select_row(guide, G.selected - 1);
      else if (guide->category_count) G.filter_focus = 1;
      break;
    case K_DOWN:
      if (G.filter_focus && G.row_count) G.filter_focus = 0;
      else if (G.selected + 1 < G.row_count) select_row(guide, G.selected + 1);
      break;
    case K_LEFT: if (!G.filter_focus && G.row_count) step_programme(guide, -1); break;
    case K_RIGHT: if (!G.filter_focus && G.row_count) step_programme(guide, 1); break;
    case K_CH_UP: step_day(guide, 1); break;
    case K_CH_DOWN: step_day(guide, -1); break;
    case K_GREEN: jump_now(guide); break;
    case K_RED: if (guide->category_count) open_filter(); break;
    case K_OK:
      if (G.filter_focus) open_filter();
      else watch_channel();
      break;
    default: return 1;
  }
  refresh_rows(guide);
  if (key != K_OK) sound_focus();
  return 1;
}

static float time_x(time_t value) {
  return TIME_LEFT + (float)difftime(value, G.window) * (RIGHT - TIME_LEFT) / WINDOW;
}

static void show_time(time_t value, char *output, size_t capacity) {
  struct tm local;
  localtime_r(&value, &local);
  app_fmt_hm(local.tm_hour, local.tm_min, output, capacity);
}

static const char *programme_title(const GuideSlot *slot) {
  return slot && slot->title[0] ? slot->title : T("No programme information");
}

static void header_action(int key, int unused) {
  (void)unused;
  liveguide_key(key);
}

static void menu_choose(int index, int unused) {
  (void)unused;
  const XmltvGuide *guide = xmltv_live_guide();
  if (!G.menu_open || !guide || G.revision != xmltv_live_revision() ||
      index < 0 || (size_t)index >= G.option_count) return;
  apply_filter(guide, (size_t)index);
}

static void menu_scroll(int direction, int unused) {
  (void)unused;
  if (!G.menu_open) return;
  if (direction < 0 && G.menu_first) G.menu_first--;
  if (direction > 0 && G.menu_first + MENU_ROWS < G.option_count) G.menu_first++;
  if (G.menu_selected < G.menu_first) G.menu_selected = G.menu_first;
  if (G.menu_selected >= G.menu_first + MENU_ROWS) G.menu_selected = G.menu_first + MENU_ROWS - 1;
}

static void draw_filter(const XmltvGuide *guide, int pointer) {
  if (!guide->category_count) return;
  gfx_rrect(FILTER_X, 62, FILTER_W, 48, 10, G.filter_focus ? ACC : WHITE_A(20));
  uint32_t fg = G.filter_focus ? ACC_FG : WHITE_A(235);
  text_draw(category_label(guide, G.filter), FILTER_X + 19, 73, 23, 700, fg, 0, FILTER_W - 70, ALIGN_LEFT);
  text_draw("▾", FILTER_X + FILTER_W - 30, 72, 24, 700, fg, 0, 30, ALIGN_CENTER);
  if (pointer && !G.menu_open) hit_act(FILTER_X, 62, FILTER_W, 48, header_action, K_RED, 0);
  if (!G.menu_open) return;

  if (pointer) hit_shield(0, 0, SB_W, SB_H);
  float top = 120, row_h = 49;
  size_t shown = G.option_count - G.menu_first;
  if (shown > MENU_ROWS) shown = MENU_ROWS;
  gfx_rrect(FILTER_X, top, FILTER_W, 72 + shown * row_h, 12, RGB(40, 34, 55));
  if (G.menu_first) {
    text_draw("▴", FILTER_X + FILTER_W / 2, top + 3, 24, 700, WHITE_A(230), 0, 80, ALIGN_CENTER);
    if (pointer) hit_act(FILTER_X, top, FILTER_W, 36, menu_scroll, -1, 0);
  }
  for (size_t i = 0; i < shown; i++) {
    size_t index = G.menu_first + i;
    uint16_t id = G.options[index];
    float y = top + 36 + i * row_h;
    int focused = index == G.menu_selected;
    fg = focused ? ACC_FG : WHITE_A(236);
    if (focused) gfx_rrect(FILTER_X + 8, y + 2, FILTER_W - 16, row_h - 4, 8, ACC);
    if (id) gfx_rrect(FILTER_X + 23, y + 19, 12, 12, 6, category_color(guide, id));
    text_draw(category_label(guide, id), FILTER_X + 49, y + 12, 23, 650, fg, 0, FILTER_W - 110, ALIGN_LEFT);
    if (id == G.filter)
      text_draw("✓", FILTER_X + FILTER_W - 35, y + 12, 23, 700, fg, 0, 26, ALIGN_CENTER);
    if (pointer) hit_act(FILTER_X + 8, y, FILTER_W - 16, row_h, menu_choose, (int)index, 0);
  }
  if (G.menu_first + shown < G.option_count) {
    float y = top + 36 + shown * row_h;
    text_draw("▾", FILTER_X + FILTER_W / 2, y + 4, 24, 700, WHITE_A(230), 0, 80, ALIGN_CENTER);
    if (pointer) hit_act(FILTER_X, y, FILTER_W, 36, menu_scroll, 1, 0);
  }
}

static void header_button(float x, float width, const char *label, int key, int enabled, int pointer) {
  gfx_rrect(x, 62, width, 48, 10, WHITE_A(enabled ? 20 : 8));
  text_draw(label, x + width / 2, 73, 23, 700, WHITE_A(enabled ? 235 : 95), 0, width - 12, ALIGN_CENTER);
  if (pointer && enabled) hit_act(x, 62, width, 48, header_action, key, 0);
}

static void programme_focus(int row, int offset) {
  const XmltvGuide *guide = xmltv_live_guide();
  if (!liveguide_on() || !guide || G.revision != xmltv_live_revision() ||
      row < 0 || (size_t)row >= G.row_count) return;
  G.filter_focus = 0;
  select_row(guide, (size_t)row);
  if (offset >= 0) select_time(guide, G.window + offset);
}

static void programme_click(int row, int offset) {
  if (!liveguide_on()) return;
  programme_focus(row, offset);
  watch_channel();
}

static void channel_label(const GuideChannel *channel, char *out, size_t cap) {
  size_t n = strlen(channel->number);
  int has_number = !strncmp(channel->name, channel->number, n) &&
                   (!channel->name[n] || channel->name[n] == ' ');
  if (n && !has_number) snprintf(out, cap, "%s  %s", channel->number, channel->name);
  else snprintf(out, cap, "%s", channel->name);
}

static void metadata_ready(cJSON *meta, void *unused) {
  (void)meta;
  (void)unused;
}

static const cJSON *programme_meta(const GuideSlot *slot) {
  if (!slot || !slot->imdb[0]) {
    G.meta_id[0] = 0;
    return NULL;
  }
  int series = slot->episode > 0;
  if (strcmp(slot->imdb, G.meta_id) || series != G.meta_series) {
    snprintf(G.meta_id, sizeof G.meta_id, "%s", slot->imdb);
    G.meta_series = series;
    G.meta_requested = 0;
    G.meta_since = app_now();
  }
  const char *type = series ? "series" : "movie";
  const cJSON *meta = sb_meta_cached(type, slot->imdb);
  if (!meta && !G.meta_requested && app_now() - G.meta_since >= 0.18) {
    G.meta_requested = 1;
    sb_meta(type, slot->imdb, metadata_ready, NULL);
  }
  return meta;
}

static const cJSON *programme_episode(const GuideSlot *slot, const cJSON *meta) {
  if (!meta || !slot->episode) return NULL;
  char id[SB_VID];
  snprintf(id, sizeof id, "%s:%d:%d", slot->imdb, slot->season, slot->episode);
  const cJSON *video;
  cJSON_ArrayForEach(video, js_arr(meta, "videos")) {
    if (!strcmp(js_str(video, "id", ""), id) ||
        ((int)js_num(video, "season", -1) == slot->season &&
         (int)js_num(video, "episode", -1) == slot->episode)) return video;
  }
  return NULL;
}

#define ART_W 320
#define ART_H 180
#define ART_RADIUS 12

static GLuint programme_image(const char *url) {
  return url && *url ? img_get_shaped(url, ART_W, ART_H, ART_RADIUS, 1) : 0;
}

static GLuint programme_art(const GuideSlot *slot, const cJSON *meta, const cJSON *episode) {
  if (!slot) return 0;
  const char *thumb = js_str(episode, "thumbnail", "");
  GLuint tex = programme_image(thumb);
  if (!tex) tex = programme_image(slot->artwork);
  char url[512];
  if (!tex && !thumb[0] && slot->episode && slot->imdb[0]) {
    snprintf(url, sizeof url, "https://episodes.metahub.space/%s/%d/%d/w780.jpg",
             slot->imdb, slot->season, slot->episode);
    tex = programme_image(url);
  }
  if (tex || !slot->imdb[0]) return tex;
  Item item = {0};
  if (meta) sb_fill_item(&item, meta, slot->episode ? "series" : "movie");
  if (!item.id[0]) snprintf(item.id, sizeof item.id, "%s", slot->imdb);
  tex = programme_image(sb_bg_small(&item, url, sizeof url));
  if (tex) return tex;
  return programme_image(sb_poster_of(&item, url, sizeof url));
}

static void focused_programme(const XmltvGuide *guide, time_t now) {
  const GuideSlot *slot = xmltv_guide_now(guide, G.channel, G.cursor);
  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, G.channel, &count);
  const GuideSlot *following = NULL;
  if (slot) {
    for (size_t i = 0; i < count; i++) {
      if (slots[i].start >= slot->stop) { following = &slots[i]; break; }
    }
  }
  const cJSON *meta = programme_meta(slot);
  const cJSON *episode = slot ? programme_episode(slot, meta) : NULL;
  gfx_rrect(LEFT, 130, RIGHT - LEFT, 212, 18, RGB(27, 25, 40));
  const GuideChannel *channel = row_channel(guide, G.selected);
  GLuint art = programme_art(slot, meta, episode);
  float x = LEFT + 24;
  if (slot && (slot->artwork || slot->imdb[0])) {
    if (art) ph_picture(art, LEFT + 16, 146, ART_W, ART_H, ART_RADIUS, WHITE_A(255));
    else ph_surface(LEFT + 16, 146, ART_W, ART_H, ART_RADIUS);
    x += ART_W + 14;
  }
  float width = 1360 - x;
  char name[120], info[240];
  channel_label(channel, name, sizeof name);
  snprintf(info, sizeof info, "%s", name);
  if (slot) {
    char start[24], stop[24];
    show_time(slot->start, start, sizeof start);
    show_time(slot->stop, stop, sizeof stop);
    snprintf(info, sizeof info, "%s  ·  %s – %s%s%s%s%s", name, start, stop,
             slot->year[0] ? "  ·  " : "", slot->year, slot->rating[0] ? "  ·  " : "", slot->rating);
  }
  text_draw(info, x, 149, 21, 700, ACC2, 0, width, ALIGN_LEFT);
  text_draw(programme_title(slot), x, 180, 34, 750, WHITE_A(255), 0, width, ALIGN_LEFT);
  if (slot) {
    const char *subtitle = slot->subtitle[0] ? slot->subtitle : js_str(episode, "name", js_str(episode, "title", ""));
    const char *description = slot->description;
    if (!description) description = js_str(episode, "overview", js_str(episode, "description", ""));
    if (!description[0]) description = js_str(meta, "description", "");
    float y = 224;
    if (slot->episode || subtitle[0]) {
      char detail[180];
      if (slot->episode)
        snprintf(detail, sizeof detail, "S%02dE%02d%s%s", slot->season, slot->episode, subtitle[0] ? "  ·  " : "", subtitle);
      else snprintf(detail, sizeof detail, "%s", subtitle);
      text_draw(detail, x, y, 21, 650, WHITE_A(225), 0, width, ALIGN_LEFT);
      y += 29;
    }
    text_draw_wrapped(description, x, y, width, y > 224 ? 3 : 4, 21, 500, WHITE_A(190), 0, ALIGN_LEFT, 24);
  }
  if (following) {
    const char *label = slot->start <= now && now < slot->stop ? T("Up next") : T("Following programme");
    text_draw(label, 1390, 151, 20, 700, WHITE_A(165), 0, 409, ALIGN_LEFT);
    text_draw(programme_title(following), 1390, 183, 25, 650, WHITE_A(245), 0, 409, ALIGN_LEFT);
  }
  if (slot) {
    for (size_t i = 0; i < 3 && slot->categories[i]; i++) {
      uint16_t id = slot->categories[i];
      float y = (following ? 227 : 154) + (float)i * 31;
      gfx_rrect(1390, y + 8, 10, 10, 5, category_color(guide, id));
      text_draw(category_label(guide, id), 1411, y, 20, 600, WHITE_A(218), 0, 385, ALIGN_LEFT);
    }
  }
}

static void draw_row(const XmltvGuide *guide, size_t row, float y, time_t now, int pointer) {
  const GuideChannel *channel = row_channel(guide, row);
  int selected = row == G.selected;
  gfx_rrect(LEFT, y + 2, TIME_LEFT - LEFT - 8, ROW_HEIGHT - 6, 9,
            selected ? RGB(55, 47, 80) : RGB(31, 28, 46));
  char name[120];
  channel_label(channel, name, sizeof name);
  text_draw(name, LEFT + 16, y + 26, 22, 700,
            WHITE_A(selected ? 255 : 205), 0, TIME_LEFT - LEFT - 34, ALIGN_LEFT);
  if (pointer) hit_add(LEFT, y, TIME_LEFT - LEFT - 8, ROW_HEIGHT, programme_focus, programme_click, (int)row, -1);

  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, channel->key, &count);
  const GuideSlot *focus = selected && !G.filter_focus ? xmltv_guide_now(guide, channel->key, G.cursor) : NULL;
  int visible = 0;
  time_t end = G.window + WINDOW;
  for (size_t i = 0; i < count; i++) {
    const GuideSlot *slot = &slots[i];
    if (slot->start >= end) break;
    if (slot->stop <= G.window) continue;
    time_t start = slot->start > G.window ? slot->start : G.window;
    time_t stop = slot->stop < end ? slot->stop : end;
    float x = time_x(start), width = time_x(stop) - x;
    if (width <= 3) continue;
    int active = slot->start <= now && now < slot->stop;
    int focused = slot == focus;
    int matches = !G.filter || xmltv_slot_has_category(slot, G.filter);
    uint16_t category = matches && G.filter ? G.filter : slot->categories[0];
    gfx_rrect(x + 2, y + 3, width - 3, ROW_HEIGHT - 8, 8,
              focused ? ACC : active ? RGB(64, 47, 82) : RGB(38, 34, 54));
    if (category && matches && width > 12)
      gfx_rrect(x + 7, y + ROW_HEIGHT - 12, width - 13, 3, 1, category_color(guide, category));
    if (width > 42) {
      uint32_t fg = focused ? ACC_FG : WHITE_A(matches ? 237 : 140);
      text_draw(programme_title(slot), x + 13, y + 19, 22, 700, fg, 0, width - 24, ALIGN_LEFT);
      if (slot->subtitle[0])
        text_draw(slot->subtitle, x + 13, y + 47, 18, 500, focused ? ACC_FG : WHITE_A(matches ? 175 : 110), 0, width - 24, ALIGN_LEFT);
    }
    if (pointer) hit_add(x, y, width, ROW_HEIGHT, programme_focus, programme_click, (int)row, (int)(start - G.window));
    visible = 1;
  }
  if (!visible)
    text_draw(T("No listings"), TIME_LEFT + 14, y + 31, 21, 500, WHITE_A(130), 0, 300, ALIGN_LEFT);
}

void liveguide_draw(int pointer) {
  if (!liveguide_on()) return;
  gfx_rect(0, 0, SB_W, SB_H, RGB(16, 14, 24));
  if (pointer) hit_shield(0, 0, SB_W, SB_H);
  text_draw(T("Programme guide"), LEFT, 56, 43, 800, WHITE_A(255), 0, 425, ALIGN_LEFT);
  if (!liveguide_available()) {
    text_draw(T("No programme listings available"), LEFT, 163, 28, 600, WHITE_A(185), 0, 950, ALIGN_LEFT);
    key_hint(LEFT, 1001, K_BACK, T("Channels"), WHITE_A(217), 0);
    return;
  }

  const XmltvGuide *guide = xmltv_live_guide();
  refresh_rows(guide);
  time_t now = time(NULL);
  char day[72];
  struct tm local;
  localtime_r(&G.cursor, &local);
  strftime(day, sizeof day, "%a, %b %d", &local);
  header_button(1115, 154, T("Previous day"), K_CH_DOWN, day_available(guide, -1), pointer);
  text_draw(day, 1370, 72, 24, 700, WHITE_A(236), 0, 192, ALIGN_CENTER);
  header_button(1470, 154, T("Next day"), K_CH_UP, day_available(guide, 1), pointer);
  header_button(1640, 184, T("Now"), K_GREEN, 1, pointer);
  if (G.row_count) focused_programme(guide, now);
  else {
    programme_meta(NULL);
    text_draw(T("No listings in this category for these times"), LEFT, 172, 28, 600, WHITE_A(185), 0, 1150, ALIGN_LEFT);
  }

  float bottom = GRID_TOP + VISIBLE_ROWS * ROW_HEIGHT;
  gfx_rrect(TIME_LEFT, GRID_TOP - 5, RIGHT - TIME_LEFT, bottom - GRID_TOP + 5, 10, RGB(23, 20, 35));
  for (int i = 0; i < WINDOW / HALF_HOUR; i++) {
    time_t tick = G.window + i * HALF_HOUR;
    char label[24];
    show_time(tick, label, sizeof label);
    float x = time_x(tick);
    text_draw(label, x + 8, GRID_TOP - 40, 22, 600, WHITE_A(174), 0, 210, ALIGN_LEFT);
    gfx_rect(x, GRID_TOP - 6, 1, bottom - GRID_TOP + 6, WHITE_A(25));
  }
  for (size_t i = 0; i < VISIBLE_ROWS && G.first + i < G.row_count; i++)
    draw_row(guide, G.first + i, GRID_TOP + (float)i * ROW_HEIGHT, now, pointer);
  if (now >= G.window && now < G.window + WINDOW)
    gfx_rect(time_x(now), GRID_TOP - 8, 2, bottom - GRID_TOP + 8, ACC2);

  float x = LEFT, y = 997;
  if (G.filter_focus || G.row_count)
    x += key_hint(x, y, K_OK, G.filter_focus ? T("Select category") : T("Watch live"), WHITE_A(215), 0) + 34;
  x += key_hint(x, y, K_BACK, T("Channels"), WHITE_A(215), 0) + 34;
  x += key_hint(x, y, K_GREEN, T("Now"), WHITE_A(215), 0) + 34;
  if (guide->category_count) key_hint(x, y, K_RED, T("Categories"), WHITE_A(215), 0);
  text_draw(T("CH +/− to change day"), RIGHT, 982, 22, 600, WHITE_A(174), 0, 455, ALIGN_RIGHT);
  draw_filter(guide, pointer);
}
