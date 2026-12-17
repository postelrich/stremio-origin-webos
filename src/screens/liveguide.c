#include "screens/liveguide.h"
#include "core/app.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/xmltv_live.h"
#include "ui/gfx.h"
#include "ui/sound.h"
#include "ui/text.h"
#include "ui/widgets.h"

#include <stdio.h>
#include <time.h>

#define LEFT 96.0f
#define RIGHT 1824.0f
#define TIME_LEFT 422.0f
#define GRID_TOP 366.0f
#define ROW_HEIGHT 90.0f
#define VISIBLE_ROWS 6
#define HALF_HOUR 1800
#define WINDOW (6 * HALF_HOUR)

static struct {
  void (*watch)(uint64_t);
  uint64_t channel;
  size_t selected, first;
  time_t cursor, window;
} G;

int liveguide_available(void) {
  const XmltvGuide *guide = xmltv_live_guide();
  return guide && guide->channel_count && guide->slot_count;
}

int liveguide_on(void) { return G.watch != NULL; }

void liveguide_close(void) { G.watch = NULL; G.channel = 0; G.selected = G.first = 0; }

static time_t half_hour(time_t value) {
  struct tm local;
  localtime_r(&value, &local);
  return value - local.tm_min % 30 * 60 - local.tm_sec;
}

static void select_row(const XmltvGuide *guide, size_t row) {
  G.selected = row;
  G.channel = guide->channels[row].key;
  if (row < G.first) G.first = row;
  if (row >= G.first + VISIBLE_ROWS) G.first = row - VISIBLE_ROWS + 1;
  size_t last_page = guide->channel_count > VISIBLE_ROWS ? guide->channel_count - VISIBLE_ROWS : 0;
  if (G.first > last_page) G.first = last_page;
}

static void restore_row(const XmltvGuide *guide) {
  if (G.selected < guide->channel_count && guide->channels[G.selected].key == G.channel) return;
  for (size_t i = 0; i < guide->channel_count; i++) {
    if (guide->channels[i].key == G.channel) { select_row(guide, i); return; }
  }
  select_row(guide, 0);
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
  restore_row(guide);
  jump_now(guide);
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
  if (G.watch && G.channel) G.watch(G.channel);
}

int liveguide_key(int key) {
  if (!liveguide_on()) return 0;
  if (key == K_BACK || key == K_BLUE || key == K_YELLOW) {
    liveguide_close();
    return 1;
  }
  if (!liveguide_available()) return 1;
  const XmltvGuide *guide = xmltv_live_guide();
  restore_row(guide);
  switch (key) {
    case K_UP:
      if (G.selected) select_row(guide, G.selected - 1);
      break;
    case K_DOWN:
      if (G.selected + 1 < guide->channel_count) select_row(guide, G.selected + 1);
      break;
    case K_LEFT: step_programme(guide, -1); break;
    case K_RIGHT: step_programme(guide, 1); break;
    case K_CH_UP: step_day(guide, 1); break;
    case K_CH_DOWN: step_day(guide, -1); break;
    case K_GREEN: jump_now(guide); break;
    case K_OK: watch_channel(); break;
    default: return 1;
  }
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

static void header_button(float x, float width, const char *label, int key, int enabled, int pointer) {
  gfx_rrect(x, 62, width, 48, 10, WHITE_A(enabled ? 20 : 8));
  text_draw(label, x + width / 2, 73, 23, 700, WHITE_A(enabled ? 235 : 95), 0, width - 12, ALIGN_CENTER);
  if (pointer && enabled) hit_act(x, 62, width, 48, header_action, key, 0);
}

static void programme_focus(int row, int offset) {
  const XmltvGuide *guide = xmltv_live_guide();
  if (!liveguide_on() || !guide || row < 0 || (size_t)row >= guide->channel_count) return;
  select_row(guide, (size_t)row);
  if (offset >= 0) select_time(guide, G.window + offset);
}

static void programme_click(int row, int offset) {
  if (!liveguide_on()) return;
  programme_focus(row, offset);
  watch_channel();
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
  gfx_rrect(LEFT, 135, RIGHT - LEFT, 158, 18, RGB(27, 25, 40));
  const GuideChannel *channel = &guide->channels[G.selected];
  text_draw(channel->name, LEFT + 24, 152, 22, 700, ACC2, 0, 925, ALIGN_LEFT);
  text_draw(programme_title(slot), LEFT + 24, 189, 36, 750, WHITE_A(255), 0, 945, ALIGN_LEFT);
  if (slot) {
    char start[24], stop[24], detail[190];
    show_time(slot->start, start, sizeof start);
    show_time(slot->stop, stop, sizeof stop);
    snprintf(detail, sizeof detail, "%s – %s%s%s", start, stop, slot->subtitle[0] ? "  ·  " : "", slot->subtitle);
    text_draw(detail, LEFT + 24, 243, 22, 500, WHITE_A(195), 0, 945, ALIGN_LEFT);
  }
  if (following) {
    const char *label = slot->start <= now && now < slot->stop ? T("Up next") : T("Following programme");
    text_draw(label, 1115, 166, 21, 700, WHITE_A(165), 0, 670, ALIGN_LEFT);
    text_draw(programme_title(following), 1115, 207, 28, 650, WHITE_A(245), 0, 670, ALIGN_LEFT);
  }
}

static void draw_row(const XmltvGuide *guide, size_t row, float y, time_t now, int pointer) {
  const GuideChannel *channel = &guide->channels[row];
  int selected = row == G.selected;
  gfx_rrect(LEFT, y + 2, TIME_LEFT - LEFT - 8, ROW_HEIGHT - 6, 9,
            selected ? RGB(55, 47, 80) : RGB(31, 28, 46));
  text_draw(channel->name, LEFT + 16, y + 29, 22, 700,
            WHITE_A(selected ? 255 : 205), 0, TIME_LEFT - LEFT - 34, ALIGN_LEFT);
  if (pointer) hit_add(LEFT, y, TIME_LEFT - LEFT - 8, ROW_HEIGHT, programme_focus, programme_click, (int)row, -1);

  size_t count;
  const GuideSlot *slots = xmltv_guide_channel_slots(guide, channel->key, &count);
  const GuideSlot *focus = selected ? xmltv_guide_now(guide, channel->key, G.cursor) : NULL;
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
    gfx_rrect(x + 2, y + 3, width - 3, ROW_HEIGHT - 8, 8,
              focused ? ACC : active ? RGB(64, 47, 82) : RGB(38, 34, 54));
    if (width > 42) {
      uint32_t fg = focused ? ACC_FG : WHITE_A(237);
      text_draw(programme_title(slot), x + 13, y + 19, 22, 700, fg, 0, width - 24, ALIGN_LEFT);
      if (slot->subtitle[0])
        text_draw(slot->subtitle, x + 13, y + 51, 18, 500, focused ? ACC_FG : WHITE_A(175), 0, width - 24, ALIGN_LEFT);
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
  text_draw(T("Programme guide"), LEFT, 56, 43, 800, WHITE_A(255), 0, 845, ALIGN_LEFT);
  if (!liveguide_available()) {
    text_draw(T("No programme listings available"), LEFT, 163, 28, 600, WHITE_A(185), 0, 950, ALIGN_LEFT);
    key_hint(LEFT, 1001, K_BACK, T("Channels"), WHITE_A(217), 0);
    return;
  }

  const XmltvGuide *guide = xmltv_live_guide();
  restore_row(guide);
  time_t now = time(NULL);
  char day[72];
  struct tm local;
  localtime_r(&G.cursor, &local);
  strftime(day, sizeof day, "%a, %b %d", &local);
  header_button(1115, 154, T("Previous day"), K_CH_DOWN, day_available(guide, -1), pointer);
  text_draw(day, 1370, 72, 24, 700, WHITE_A(236), 0, 192, ALIGN_CENTER);
  header_button(1470, 154, T("Next day"), K_CH_UP, day_available(guide, 1), pointer);
  header_button(1640, 184, T("Now"), K_GREEN, 1, pointer);
  focused_programme(guide, now);

  float bottom = GRID_TOP + VISIBLE_ROWS * ROW_HEIGHT;
  gfx_rrect(TIME_LEFT, GRID_TOP - 5, RIGHT - TIME_LEFT, bottom - GRID_TOP + 5, 10, RGB(23, 20, 35));
  for (int i = 0; i < WINDOW / HALF_HOUR; i++) {
    time_t tick = G.window + i * HALF_HOUR;
    char label[24];
    show_time(tick, label, sizeof label);
    float x = time_x(tick);
    text_draw(label, x + 8, 324, 22, 600, WHITE_A(174), 0, 210, ALIGN_LEFT);
    gfx_rect(x, GRID_TOP - 6, 1, bottom - GRID_TOP + 6, WHITE_A(25));
  }
  for (size_t i = 0; i < VISIBLE_ROWS && G.first + i < guide->channel_count; i++)
    draw_row(guide, G.first + i, GRID_TOP + (float)i * ROW_HEIGHT, now, pointer);
  if (now >= G.window && now < G.window + WINDOW)
    gfx_rect(time_x(now), GRID_TOP - 8, 2, bottom - GRID_TOP + 8, ACC2);

  float x = LEFT, y = 997;
  x += key_hint(x, y, K_OK, T("Watch live"), WHITE_A(215), 0) + 34;
  x += key_hint(x, y, K_BACK, T("Channels"), WHITE_A(215), 0) + 34;
  key_hint(x, y, K_GREEN, T("Now"), WHITE_A(215), 0);
  text_draw(T("CH +/− to change day"), RIGHT, 982, 22, 600, WHITE_A(174), 0, 455, ALIGN_RIGHT);
}
