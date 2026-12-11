// Anemone — a Jellyfin remote for Pebble, in the spirit of Skipstone.
//
// The first screen lists the players on your Jellyfin server (Jellyfin Media Player on a PC, Jellyfin Web, Android
// TV, phones...), each with a little drawing of what it is and what it's playing. Pick one for the remote: what's on,
// how far in, the volume, and a dark action bar of drawn controls. Hold SELECT to move between four sets of buttons,
// like Skipstone's option sets:
//
//   Playback  UP back 10 s   SELECT play/pause   DOWN forward 30 s   (hold UP / DOWN: previous / next)
//   Volume    UP louder      SELECT mute         DOWN quieter
//   Navigate  UP up          SELECT OK           DOWN down           (hold UP / DOWN: left / right)
//   Extras    UP back        SELECT home         DOWN stop
//
// Every picture (the anemone, the players, the controls) is drawn here by hand with the graphics calls.

#include <pebble.h>

// ---------------------------------------------------------------------------------------------------------------
// What the phone sent
// ---------------------------------------------------------------------------------------------------------------

#define MAX_PLAYERS 8
typedef struct { char key[13]; char name[24]; char client[24]; char now[40]; uint8_t kind, playing; } Player;
static Player P[MAX_PLAYERS];
static int s_np;
static bool s_have_list;

static struct { char key[13]; char title[64]; char sub[64]; int8_t state; int32_t pos, dur; int16_t vol; uint8_t flags; time_t at; } N;
static int s_status = -1;                 // -1 nothing yet, 0 fine, 1 not set up / signed out, 2 problem, 3 working
static char s_status_text[112];
static int s_back = 10, s_fwd = 30;       // seconds UP / DOWN skip in Playback (from the settings)

enum { CMD_LIST = 1, CMD_OPEN, CMD_CLOSE, CMD_PLAYPAUSE = 10, CMD_STOP, CMD_NEXT, CMD_PREV, CMD_SEEK,
  CMD_VOLUP = 20, CMD_VOLDOWN, CMD_MUTE, CMD_UP = 30, CMD_DOWN, CMD_LEFT, CMD_RIGHT, CMD_SELECT, CMD_BACK, CMD_HOME };
enum { MODE_PLAY, MODE_VOL, MODE_NAV, MODE_EXTRA, MODES };
static int s_mode;
static const char *MODE_NAMES[] = { "Playback", "Volume", "Navigate", "Extras" };

// ---------------------------------------------------------------------------------------------------------------
// Colours: Jellyfin's violet-to-blue, a dark action bar
// ---------------------------------------------------------------------------------------------------------------

#define C_VIOLET PBL_IF_COLOR_ELSE(GColorVividViolet, GColorBlack)
#define C_BLUE   PBL_IF_COLOR_ELSE(GColorVividCerulean, GColorBlack)
#define C_DEEP   PBL_IF_COLOR_ELSE(GColorIndigo, GColorBlack)
#define C_SUB    PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack)
#define C_TRACK  PBL_IF_COLOR_ELSE(GColorLightGray, GColorBlack)
#define C_BAR    GColorBlack
#define C_ICON   PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorWhite)

static GFont F14, F14B, F18B, F24B;
static bool s_big;

static void text(GContext *ctx, const char *s, GFont f, GRect r, GTextAlignment a, GColor c) {
  graphics_context_set_text_color(ctx, c);
  graphics_draw_text(ctx, s, f, r, GTextOverflowModeTrailingEllipsis, a, NULL);
}
#define wrap text                         // wraps to the box's height, with … if it runs over
static void pen(GContext *ctx, GColor c, int w) {
  graphics_context_set_stroke_color(ctx, c);
  graphics_context_set_fill_color(ctx, c);
  graphics_context_set_stroke_width(ctx, w);
}
static void tri(GContext *ctx, GPoint a, GPoint b, GPoint c) {
  GPoint pts[3] = { a, b, c };
  GPathInfo info = { .num_points = 3, .points = pts };
  GPath *p = gpath_create(&info);
  if (!p) return;
  gpath_draw_filled(ctx, p);
  gpath_draw_outline(ctx, p);
  gpath_destroy(p);
}

// ---------------------------------------------------------------------------------------------------------------
// Hand-drawn pictures
// ---------------------------------------------------------------------------------------------------------------

// The anemone: a round body on a foot, and swaying tentacles each tipped with a bead.
static void anemone(GContext *ctx, GPoint c, int s, GColor body, GColor tips) {
  pen(ctx, body, s >= 40 ? 3 : 2);
  int n = 5;
  for (int i = 0; i < n; i++) {
    int dx = (i - n / 2) * s / 6;
    GPoint base = GPoint(c.x + dx / 2, c.y);
    GPoint mid = GPoint(c.x + dx + (i % 2 ? s / 14 : -s / 14), c.y - s / 3);
    GPoint tip = GPoint(c.x + dx * 3 / 2 + (i % 2 ? -s / 16 : s / 16), c.y - s * 3 / 5 + (i == n / 2 ? -s / 10 : 0));
    graphics_draw_line(ctx, base, mid);
    graphics_draw_line(ctx, mid, tip);
    graphics_context_set_fill_color(ctx, tips);
    graphics_fill_circle(ctx, tip, s / 14 + 1);
    graphics_context_set_fill_color(ctx, body);
  }
  graphics_fill_circle(ctx, GPoint(c.x, c.y + s / 10), s / 4);
  graphics_fill_rect(ctx, GRect(c.x - s / 3, c.y + s / 6, 2 * s / 3 + 1, s / 6), s / 12, GCornersAll);
}

// The players: a computer, a TV, a phone, a tablet, a browser window, a speaker.
static void device(GContext *ctx, GPoint c, int kind, GColor col, GColor bg) {
  pen(ctx, col, 2);
  switch (kind) {
    case 1:  // TV with rabbit ears
      graphics_draw_round_rect(ctx, GRect(c.x - 12, c.y - 6, 25, 16), 3);
      graphics_draw_line(ctx, GPoint(c.x - 4, c.y - 13), GPoint(c.x, c.y - 7));
      graphics_draw_line(ctx, GPoint(c.x + 5, c.y - 13), GPoint(c.x + 1, c.y - 7));
      graphics_draw_line(ctx, GPoint(c.x - 7, c.y + 12), GPoint(c.x + 7, c.y + 12));
      break;
    case 2:  // phone
      graphics_draw_round_rect(ctx, GRect(c.x - 6, c.y - 12, 13, 24), 3);
      graphics_fill_rect(ctx, GRect(c.x - 2, c.y + 7, 5, 2), 0, GCornerNone);
      break;
    case 3:  // tablet
      graphics_draw_round_rect(ctx, GRect(c.x - 10, c.y - 12, 21, 25), 3);
      graphics_fill_rect(ctx, GRect(c.x - 1, c.y + 8, 3, 2), 0, GCornerNone);
      break;
    case 4:  // browser window: a title bar with three dots, and a page
      graphics_draw_round_rect(ctx, GRect(c.x - 12, c.y - 10, 25, 20), 3);
      graphics_draw_line(ctx, GPoint(c.x - 11, c.y - 4), GPoint(c.x + 11, c.y - 4));
      for (int i = 0; i < 3; i++) graphics_fill_rect(ctx, GRect(c.x - 9 + i * 4, c.y - 8, 2, 2), 0, GCornerNone);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_line(ctx, GPoint(c.x - 7, c.y + 1), GPoint(c.x + 7, c.y + 1));
      graphics_draw_line(ctx, GPoint(c.x - 7, c.y + 5), GPoint(c.x + 3, c.y + 5));
      break;
    case 5:  // speaker: a box, a cone, a dot
      graphics_draw_round_rect(ctx, GRect(c.x - 8, c.y - 12, 17, 24), 3);
      graphics_draw_circle(ctx, GPoint(c.x, c.y + 3), 5);
      graphics_fill_rect(ctx, GRect(c.x - 1, c.y - 8, 3, 3), 1, GCornersAll);
      break;
    default: // computer: a monitor on a stand
      graphics_draw_round_rect(ctx, GRect(c.x - 12, c.y - 10, 25, 17), 2);
      graphics_draw_line(ctx, GPoint(c.x, c.y + 8), GPoint(c.x, c.y + 11));
      graphics_draw_line(ctx, GPoint(c.x - 6, c.y + 12), GPoint(c.x + 6, c.y + 12));
      break;
  }
  (void)bg;
}

// The controls on the action bar.
enum { IC_PLAY, IC_PAUSE, IC_BACK, IC_FWD, IC_LOUD, IC_QUIET, IC_MUTE, IC_UP, IC_DOWN, IC_OK, IC_RETURN, IC_HOME, IC_STOP };
static void speaker(GContext *ctx, GPoint c, GColor col) {
  pen(ctx, col, 1);
  graphics_fill_rect(ctx, GRect(c.x - 8, c.y - 3, 5, 7), 0, GCornerNone);
  tri(ctx, GPoint(c.x - 4, c.y - 3), GPoint(c.x - 4, c.y + 3), GPoint(c.x + 1, c.y));
  tri(ctx, GPoint(c.x - 4, c.y - 3), GPoint(c.x + 1, c.y - 8), GPoint(c.x + 1, c.y + 8));
  tri(ctx, GPoint(c.x - 4, c.y + 3), GPoint(c.x + 1, c.y - 8), GPoint(c.x + 1, c.y + 8));
}
static void icon(GContext *ctx, int which, GPoint c, GColor col) {
  pen(ctx, col, 2);
  switch (which) {
    case IC_PLAY: tri(ctx, GPoint(c.x - 5, c.y - 8), GPoint(c.x - 5, c.y + 8), GPoint(c.x + 8, c.y)); break;
    case IC_PAUSE:
      graphics_fill_rect(ctx, GRect(c.x - 6, c.y - 8, 4, 17), 1, GCornersAll);
      graphics_fill_rect(ctx, GRect(c.x + 3, c.y - 8, 4, 17), 1, GCornersAll);
      break;
    case IC_BACK:
      tri(ctx, GPoint(c.x, c.y - 6), GPoint(c.x, c.y + 6), GPoint(c.x - 8, c.y));
      tri(ctx, GPoint(c.x + 8, c.y - 6), GPoint(c.x + 8, c.y + 6), GPoint(c.x, c.y));
      break;
    case IC_FWD:
      tri(ctx, GPoint(c.x, c.y - 6), GPoint(c.x, c.y + 6), GPoint(c.x + 8, c.y));
      tri(ctx, GPoint(c.x - 8, c.y - 6), GPoint(c.x - 8, c.y + 6), GPoint(c.x, c.y));
      break;
    case IC_LOUD: case IC_QUIET: case IC_MUTE:
      speaker(ctx, GPoint(c.x - 1, c.y), col);
      pen(ctx, col, 2);
      if (which == IC_MUTE) {
        graphics_draw_line(ctx, GPoint(c.x + 3, c.y - 4), GPoint(c.x + 9, c.y + 4));
        graphics_draw_line(ctx, GPoint(c.x + 9, c.y - 4), GPoint(c.x + 3, c.y + 4));
      } else {
        graphics_draw_line(ctx, GPoint(c.x + 4, c.y), GPoint(c.x + 10, c.y));
        if (which == IC_LOUD) graphics_draw_line(ctx, GPoint(c.x + 7, c.y - 3), GPoint(c.x + 7, c.y + 3));
      }
      break;
    case IC_UP: case IC_DOWN: {
      int d = which == IC_UP ? -1 : 1;
      pen(ctx, col, 3);
      graphics_draw_line(ctx, GPoint(c.x - 7, c.y - 3 * d), GPoint(c.x, c.y + 4 * d));
      graphics_draw_line(ctx, GPoint(c.x + 7, c.y - 3 * d), GPoint(c.x, c.y + 4 * d));
      break;
    }
    case IC_OK:
      graphics_draw_circle(ctx, c, 8);
      graphics_fill_circle(ctx, c, 3);
      break;
    case IC_RETURN:  // a hooked arrow
      graphics_draw_arc(ctx, GRect(c.x - 7, c.y - 7, 15, 15), GOvalScaleModeFitCircle, DEG_TO_TRIGANGLE(0), DEG_TO_TRIGANGLE(200));
      pen(ctx, col, 1);
      tri(ctx, GPoint(c.x - 10, c.y - 2), GPoint(c.x - 3, c.y - 2), GPoint(c.x - 6, c.y + 4));
      break;
    case IC_HOME:
      pen(ctx, col, 1);
      tri(ctx, GPoint(c.x - 9, c.y - 1), GPoint(c.x + 9, c.y - 1), GPoint(c.x, c.y - 9));
      graphics_fill_rect(ctx, GRect(c.x - 6, c.y - 1, 13, 9), 0, GCornerNone);
      break;
    case IC_STOP: graphics_fill_rect(ctx, GRect(c.x - 6, c.y - 6, 13, 13), 2, GCornersAll); break;
  }
}

// A band in Jellyfin's violet fading into blue (four steps), with a title. Returns where the content starts.
static int band(GContext *ctx, GRect b, const char *title) {
  int h = PBL_IF_ROUND_ELSE(b.size.h / 5 + 4, s_big ? 30 : 24);
#ifdef PBL_COLOR
  const GColor steps[] = { GColorIndigo, GColorVividViolet, GColorPictonBlue, GColorVividCerulean };
  for (int i = 0; i < 4; i++) {
    graphics_context_set_fill_color(ctx, steps[i]);
    graphics_fill_rect(ctx, GRect(b.size.w * i / 4, 0, b.size.w / 4 + 1, h), 0, GCornerNone);
  }
#else
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(0, 0, b.size.w, h), 0, GCornerNone);
#endif
  text(ctx, title, F18B, GRect(4, h - 22, b.size.w - 8, 22), GTextAlignmentCenter, GColorWhite);
  return h;
}

static void mmss(char *buf, size_t n, int32_t s) {
  if (s < 0) s = 0;
  if (s >= 3600) snprintf(buf, n, "%d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
  else snprintf(buf, n, "%d:%02d", (int)(s / 60), (int)(s % 60));
}

// ---------------------------------------------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------------------------------------------

static void send_cmd(int cmd, const char *key, int32_t arg) {
#ifdef AN_DEMO
  return;
#endif
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  dict_write_uint8(it, MESSAGE_KEY_CMD, cmd);
  if (key && key[0]) dict_write_cstring(it, MESSAGE_KEY_KEY, key);
  dict_write_int32(it, MESSAGE_KEY_ARG, arg);
  app_message_outbox_send();
}

static Window *s_list_w, *s_remote_w;
static MenuLayer *s_list_m;
static Layer *s_remote_l;

static char *field(char **p) {
  char *s = *p;
  if (!s) return "";
  char *t = s;
  while (*t && *t != '\t' && *t != '\n') t++;
  if (*t) { *t = 0; *p = t + 1; } else *p = NULL;
  return s;
}
// Copies text into a fixed buffer without leaving half a UTF-8 character at the end, which Pebble won't draw.
static void copy(char *d, const char *s, size_t n) {
  strncpy(d, s, n - 1); d[n - 1] = 0;
  if (strlen(s) < n) return;
  size_t i = n - 1;
  while (i > 0 && (d[i - 1] & 0xC0) == 0x80) i--;                 // back over continuation bytes
  if (i > 0 && (d[i - 1] & 0x80)) {                                // a lead byte: is its character complete?
    unsigned char c = d[i - 1];
    size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    if ((n - 1) - (i - 1) < need) d[i - 1] = 0;
  }
}

static void parse_list(char *txt, int count) {
  s_np = 0;
  char *p = txt;
  while (p && *p && s_np < MAX_PLAYERS && s_np < count) {
    Player *pl = &P[s_np++];
    copy(pl->key, field(&p), sizeof pl->key);
    copy(pl->name, field(&p), sizeof pl->name);
    copy(pl->client, field(&p), sizeof pl->client);
    copy(pl->now, field(&p), sizeof pl->now);
    pl->kind = atoi(field(&p));
    pl->playing = atoi(field(&p));
  }
  s_have_list = true;
}

static void inbox(DictionaryIterator *it, void *ctx) {
#ifdef AN_DEMO
  return;                                  // the demo keeps its made-up players
#endif
  Tuple *t;
  if ((t = dict_find(it, MESSAGE_KEY_STATUS))) {
    s_status = t->value->int32;
    Tuple *x = dict_find(it, MESSAGE_KEY_TEXT);
    copy(s_status_text, x ? x->value->cstring : "", sizeof s_status_text);
    if (s_status == 1) { s_np = 0; s_have_list = true; }
  }
  if ((t = dict_find(it, MESSAGE_KEY_KIND))) {
    int kind = t->value->int32;
    if (kind == 1) {
      Tuple *x = dict_find(it, MESSAGE_KEY_TEXT), *c = dict_find(it, MESSAGE_KEY_COUNT);
      parse_list(x ? x->value->cstring : "", c ? c->value->int32 : 0);
    } else if (kind == 2) {
      Tuple *k = dict_find(it, MESSAGE_KEY_KEY);
      if (k && !strcmp(k->value->cstring, N.key)) {
        Tuple *x;
        if ((x = dict_find(it, MESSAGE_KEY_TITLE))) copy(N.title, x->value->cstring, sizeof N.title);
        if ((x = dict_find(it, MESSAGE_KEY_SUB))) copy(N.sub, x->value->cstring, sizeof N.sub);
        if ((x = dict_find(it, MESSAGE_KEY_STATE))) N.state = x->value->int32;
        if ((x = dict_find(it, MESSAGE_KEY_POS))) { N.pos = x->value->int32; N.at = time(NULL); }
        if ((x = dict_find(it, MESSAGE_KEY_DUR))) N.dur = x->value->int32;
        if ((x = dict_find(it, MESSAGE_KEY_VOL))) N.vol = x->value->int32;
        if ((x = dict_find(it, MESSAGE_KEY_FLAGS))) N.flags = x->value->int32;
      }
    } else if (kind == 3) {
      Tuple *a = dict_find(it, MESSAGE_KEY_ARG), *d = dict_find(it, MESSAGE_KEY_DUR);
      if (a) s_back = a->value->int32;
      if (d) s_fwd = d->value->int32;
    }
  }
  if (s_list_m) menu_layer_reload_data(s_list_m);
  if (s_remote_l) layer_mark_dirty(s_remote_l);
}

// ---------------------------------------------------------------------------------------------------------------
// The players list
// ---------------------------------------------------------------------------------------------------------------

static bool list_empty(void) { return !s_np; }
static uint16_t ls_rows(MenuLayer *m, uint16_t s, void *c) { return list_empty() ? 1 : s_np; }
static int16_t ls_h(MenuLayer *m, MenuIndex *i, void *c) {
  if (list_empty()) { GRect b = layer_get_bounds(menu_layer_get_layer(m)); return b.size.h - PBL_IF_ROUND_ELSE(40, s_big ? 34 : 28); }
  return s_big ? 56 : 48;
}
static int16_t ls_hh(MenuLayer *m, uint16_t s, void *c) { return PBL_IF_ROUND_ELSE(40, s_big ? 34 : 28); }
static uint16_t ls_secs(MenuLayer *m, void *c) { return 1; }
static void ls_header(GContext *ctx, const Layer *l, uint16_t s, void *c) {
  GRect b = layer_get_bounds(l);
  int h = band(ctx, b, "Anemone");
  (void)h;
#ifndef PBL_ROUND
  anemone(ctx, GPoint(16, b.size.h - 6), 18, GColorWhite, PBL_IF_COLOR_ELSE(GColorMelon, GColorWhite));
#endif
}

// Small equalizer bars beside a player that is playing (paused: two bars).
static void playing_mark(GContext *ctx, GPoint c, int playing, GColor col) {
  pen(ctx, col, 1);
  if (playing == 2) { graphics_fill_rect(ctx, GRect(c.x - 4, c.y - 5, 3, 10), 0, GCornerNone); graphics_fill_rect(ctx, GRect(c.x + 1, c.y - 5, 3, 10), 0, GCornerNone); return; }
  int hts[] = { 6, 11, 8 };
  for (int i = 0; i < 3; i++) graphics_fill_rect(ctx, GRect(c.x - 5 + i * 4, c.y + 5 - hts[i], 3, hts[i]), 0, GCornerNone);
}

static void ls_row(GContext *ctx, const Layer *l, MenuIndex *i, void *c) {
  GRect b = layer_get_bounds(l);
  bool sel = menu_cell_layer_is_highlighted(l);
  GColor ink = sel ? GColorWhite : GColorBlack, sub = sel ? GColorWhite : C_SUB;
  if (list_empty()) {
    // the anemone, and what to do next
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, b, 0, GCornerNone);
    anemone(ctx, GPoint(b.size.w / 2, b.size.h / 3), s_big ? 56 : 44, C_VIOLET, C_BLUE);
    const char *msg = s_status == 1 || s_status == 2 || s_status == 3 ? s_status_text
                    : !s_have_list ? "Looking for your players..." : "No players right now. Open Jellyfin on your PC or TV.";
    int my = b.size.h / 3 + (s_big ? 34 : 28);
    wrap(ctx, msg, s_big ? F18B : F14B, GRect(PBL_IF_ROUND_ELSE(22, 6), my, b.size.w - PBL_IF_ROUND_ELSE(44, 12), b.size.h - my), GTextAlignmentCenter, GColorBlack);
    return;
  }
  Player *p = &P[i->row];
  int x = PBL_IF_ROUND_ELSE(24, 6);
  device(ctx, GPoint(x + 13, b.size.h / 2), p->kind, sel ? GColorWhite : C_VIOLET, GColorWhite);
  int tx = x + 32, tw = b.size.w - tx - PBL_IF_ROUND_ELSE(30, 18);
  text(ctx, p->name, F18B, GRect(tx, b.size.h / 2 - 22, tw, 22), GTextAlignmentLeft, ink);
  text(ctx, p->now[0] ? p->now : p->client, F14, GRect(tx, b.size.h / 2, tw, 18), GTextAlignmentLeft, sub);
  if (p->playing) playing_mark(ctx, GPoint(b.size.w - PBL_IF_ROUND_ELSE(26, 10), b.size.h / 2), p->playing, sel ? GColorWhite : C_BLUE);
}

static void ls_select(MenuLayer *m, MenuIndex *i, void *c) {
  if (list_empty()) { send_cmd(CMD_LIST, NULL, 0); return; }
  Player *p = &P[i->row];
  memset(&N, 0, sizeof N);
  copy(N.key, p->key, sizeof N.key);
  copy(N.title, p->now[0] ? p->now : p->name, sizeof N.title);
  copy(N.sub, p->name, sizeof N.sub);
  N.state = p->playing;
  N.vol = -1;
  s_mode = MODE_PLAY;
  send_cmd(CMD_OPEN, p->key, 0);
  window_stack_push(s_remote_w, true);
}

// ---------------------------------------------------------------------------------------------------------------
// The remote
// ---------------------------------------------------------------------------------------------------------------

static time_t s_toast_until;              // the mode's name shows big for a moment after switching

static int32_t now_pos(void) {
  int32_t p = N.pos + (N.state == 1 ? (int32_t)(time(NULL) - N.at) : 0);
  if (N.dur && p > N.dur) p = N.dur;
  return p;
}

static void bar(GContext *ctx, GRect r, int32_t val, int32_t max, GColor fill) {
  graphics_context_set_fill_color(ctx, C_TRACK);
#ifdef PBL_COLOR
  graphics_fill_rect(ctx, r, r.size.h / 2, GCornersAll);
#else
  graphics_context_set_stroke_color(ctx, GColorBlack); graphics_context_set_stroke_width(ctx, 1);
  graphics_draw_round_rect(ctx, r, r.size.h / 2);
#endif
  if (max <= 0) return;
  int w = r.size.w * (val < 0 ? 0 : val > max ? max : val) / max;
  if (w < r.size.h) w = val > 0 ? r.size.h : 0;
  graphics_context_set_fill_color(ctx, fill);
  if (w) graphics_fill_rect(ctx, GRect(r.origin.x, r.origin.y, w, r.size.h), r.size.h / 2, GCornersAll);
}

static void remote_draw(Layer *l, GContext *ctx) {
  GRect b = layer_get_bounds(l);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  // the action bar: a dark strip down the right with this mode's three controls
  int aw = s_big ? 34 : 28;
#ifdef PBL_ROUND
  int ax = b.size.w - aw - b.size.w / 22, ay = b.size.h / 2 - 54, ah = 108;
#else
  int ax = b.size.w - aw, ay = 0, ah = b.size.h;
#endif
  graphics_context_set_fill_color(ctx, C_BAR);
  graphics_fill_rect(ctx, GRect(ax, ay, aw + PBL_IF_ROUND_ELSE(0, 4), ah), PBL_IF_ROUND_ELSE(aw / 2, 6), PBL_IF_ROUND_ELSE(GCornersAll, GCornersLeft));
  int icons[MODES][3] = {
    { IC_BACK, N.state == 1 ? IC_PAUSE : IC_PLAY, IC_FWD },
    { IC_LOUD, IC_MUTE, IC_QUIET },
    { IC_UP, IC_OK, IC_DOWN },
    { IC_RETURN, IC_HOME, IC_STOP },
  };
  int cx = ax + aw / 2;
  for (int k = 0; k < 3; k++) {
    int y = PBL_IF_ROUND_ELSE(ay + 18 + k * 36, k == 0 ? b.size.h / 6 + 4 : k == 1 ? b.size.h / 2 : b.size.h * 5 / 6 - 4);
    icon(ctx, icons[s_mode][k], GPoint(cx, y), k == 1 ? GColorWhite : C_ICON);
  }
  if (s_mode == MODE_PLAY) {
    char t[6];
    snprintf(t, sizeof t, "%d", s_back);
    text(ctx, t, F14B, GRect(ax, PBL_IF_ROUND_ELSE(ay + 26, b.size.h / 6 + 10), aw, 16), GTextAlignmentCenter, GColorWhite);
    snprintf(t, sizeof t, "%d", s_fwd);
    text(ctx, t, F14B, GRect(ax, PBL_IF_ROUND_ELSE(ay + 64, b.size.h * 5 / 6 - 28), aw, 16), GTextAlignmentCenter, GColorWhite);
  }

  // what's playing
  // round screens: keep clear of the curve, in proportion to the size of the screen
  int x = PBL_IF_ROUND_ELSE(b.size.w / 7 + 2, 6), w = ax - x - PBL_IF_ROUND_ELSE(2, 4);
  int y = PBL_IF_ROUND_ELSE(b.size.h / 10, 2);
  Player *pl = NULL;
  for (int i = 0; i < s_np; i++) if (!strcmp(P[i].key, N.key)) pl = &P[i];
  graphics_context_set_fill_color(ctx, C_VIOLET);
  graphics_fill_rect(ctx, GRect(x, y + 4, 4, 12), 2, GCornersAll);
  text(ctx, pl ? pl->name : "Player", F14B, GRect(x + 8, y, w - 8, 18), GTextAlignmentLeft, C_DEEP);
  y += 18;
  // how far in sits at a fixed height; the title gets two lines, and the album or episode two, only when they fit above it
  int by = PBL_IF_ROUND_ELSE(b.size.h * 57 / 100, b.size.h - (s_big ? 74 : 66));
  int th = s_big ? 60 : 54;
  if (N.sub[0] && (by - 18) - y - th - 2 < 19) th = 30;
  wrap(ctx, N.title, F24B, GRect(x, y, w, th), GTextAlignmentLeft, GColorBlack);
  GSize ts = graphics_text_layout_get_content_size(N.title, F24B, GRect(0, 0, w, th), GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
  y += ts.h + 2;
  int sh = (by - 18) - y - 2;
  sh = sh >= 34 ? 34 : 17;
  wrap(ctx, N.sub, F14, GRect(x, y, w, sh), GTextAlignmentLeft, C_SUB);
  GSize ss = graphics_text_layout_get_content_size(N.sub, F14, GRect(0, 0, w, sh), GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
  y += ss.h + 4;

  // how far in: Playing / Paused, the bar, then the time so far and the length
  if (y > by - 4) by = y + 2;
  const char *st = N.state == 1 ? "Playing" : N.state == 2 ? "Paused" : N.state < 0 ? "Gone" : "Stopped";
  text(ctx, st, F14B, GRect(x, by - 18, w, 18), GTextAlignmentLeft, N.state == 1 ? C_VIOLET : C_SUB);
  bar(ctx, GRect(x, by + 2, w, 6), now_pos(), N.dur, C_VIOLET);
  if (N.dur) {
    char a[12], z[12];
    mmss(a, sizeof a, now_pos()); mmss(z, sizeof z, N.dur);
    text(ctx, a, F14, GRect(x, by + 7, w, 18), GTextAlignmentLeft, C_SUB);
    text(ctx, z, F14, GRect(x, by + 7, w, 18), GTextAlignmentRight, C_SUB);
  }

  // the volume
  int vy = by + 24;
  speaker(ctx, GPoint(x + 8, vy + 7), (N.flags & 1) ? C_SUB : C_BLUE);
  if (N.flags & 1) { pen(ctx, C_SUB, 2); graphics_draw_line(ctx, GPoint(x + 12, vy + 3), GPoint(x + 18, vy + 11)); graphics_draw_line(ctx, GPoint(x + 18, vy + 3), GPoint(x + 12, vy + 11)); }
  if (N.vol >= 0) {
    char v[8]; snprintf(v, sizeof v, "%d%%", N.vol);
    bar(ctx, GRect(x + 22, vy + 5, w - 56, 5), N.vol, 100, (N.flags & 1) ? C_SUB : C_BLUE);
    text(ctx, v, F14, GRect(x, vy - 2, w, 18), GTextAlignmentRight, C_SUB);
  } else text(ctx, (N.flags & 1) ? "Muted" : "Volume", F14, GRect(x + 22, vy - 2, w - 22, 18), GTextAlignmentLeft, C_SUB);

  // the mode: four dots and its name; big for a moment after a switch
  int my = vy + 18;
  for (int k = 0; k < MODES; k++) {
    graphics_context_set_fill_color(ctx, k == s_mode ? C_VIOLET : C_TRACK);
    graphics_fill_rect(ctx, GRect(x + k * 9, my + 6, k == s_mode ? 7 : 5, 5), 2, GCornersAll);
  }
  text(ctx, MODE_NAMES[s_mode], F14B, GRect(x + 40, my - 1, w - 40, 18), GTextAlignmentLeft, GColorBlack);
  if (time(NULL) < s_toast_until) {
    GRect tr = GRect(x, b.size.h / 2 - 20, w, 40);
    graphics_context_set_fill_color(ctx, C_DEEP);
    graphics_fill_rect(ctx, tr, 8, GCornersAll);
    text(ctx, MODE_NAMES[s_mode], F24B, GRect(tr.origin.x, tr.origin.y + 4, tr.size.w, 30), GTextAlignmentCenter, GColorWhite);
  }
}

static const int PRESS[MODES][3] = {
  { CMD_SEEK, CMD_PLAYPAUSE, CMD_SEEK },
  { CMD_VOLUP, CMD_MUTE, CMD_VOLDOWN },
  { CMD_UP, CMD_SELECT, CMD_DOWN },
  { CMD_BACK, CMD_HOME, CMD_STOP },
};

static void press(int k) {
  int cmd = PRESS[s_mode][k];
  int32_t arg = s_mode == MODE_PLAY ? (k == 0 ? -1 : 1) : 0;
  send_cmd(cmd, N.key, arg);
  // show it at once; the phone confirms
  if (cmd == CMD_PLAYPAUSE && N.state > 0) { N.pos = now_pos(); N.at = time(NULL); N.state = N.state == 1 ? 2 : 1; }
  else if (cmd == CMD_SEEK && N.dur) { N.pos = now_pos() + (arg < 0 ? -s_back : s_fwd); if (N.pos < 0) N.pos = 0; N.at = time(NULL); }
  else if (cmd == CMD_MUTE) N.flags ^= 1;
  else if (cmd == CMD_STOP) N.state = 0;
  vibes_enqueue_custom_pattern((VibePattern){ .durations = (uint32_t[]){ 25 }, .num_segments = 1 });
  layer_mark_dirty(s_remote_l);
}
static void up(ClickRecognizerRef r, void *c) { press(0); }
static void sel(ClickRecognizerRef r, void *c) { press(1); }
static void down(ClickRecognizerRef r, void *c) { press(2); }
static void hold_up(ClickRecognizerRef r, void *c) {
  if (s_mode == MODE_PLAY) send_cmd(CMD_PREV, N.key, 0);
  else if (s_mode == MODE_NAV) send_cmd(CMD_LEFT, N.key, 0);
  else return;
  vibes_short_pulse();
}
static void hold_down(ClickRecognizerRef r, void *c) {
  if (s_mode == MODE_PLAY) send_cmd(CMD_NEXT, N.key, 0);
  else if (s_mode == MODE_NAV) send_cmd(CMD_RIGHT, N.key, 0);
  else return;
  vibes_short_pulse();
}
static void hold_sel(ClickRecognizerRef r, void *c) {
  s_mode = (s_mode + 1) % MODES;
  s_toast_until = time(NULL) + 2;
  vibes_short_pulse();
  layer_mark_dirty(s_remote_l);
}
static void remote_clicks(void *c) {
  window_single_click_subscribe(BUTTON_ID_UP, up);
  window_single_click_subscribe(BUTTON_ID_SELECT, sel);
  window_single_click_subscribe(BUTTON_ID_DOWN, down);
  window_long_click_subscribe(BUTTON_ID_UP, 500, hold_up, NULL);
  window_long_click_subscribe(BUTTON_ID_DOWN, 500, hold_down, NULL);
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, hold_sel, NULL);
}
static void remote_disappear(Window *w) { send_cmd(CMD_CLOSE, NULL, 0); }

static void tick(struct tm *t, TimeUnits u) { if (window_stack_get_top_window() == s_remote_w) layer_mark_dirty(s_remote_l); }

// ---------------------------------------------------------------------------------------------------------------
// Demo copy (AN_DEMO=1 pebble build): made-up players, touring the screens for the store screenshots
// ---------------------------------------------------------------------------------------------------------------

#ifdef AN_DEMO
static int s_step;
static void demo_players(void) {
  char t[] = "a1\tOffice PC\tJellyfin Media Player\tThe Expanse\t0\t1\n"
             "a2\tLiving Room TV\tJellyfin Android TV\tArrival\t1\t2\n"
             "a3\tMacBook Air\tJellyfin Web\t\t4\t0\n"
             "a4\tKitchen Speaker\tFinamp\tRumours\t5\t1\n"
             "a5\tPixel 8\tJellyfin\t\t2\t0";
  parse_list(t, 5);
  s_status = 0;
}
static void demo_next(void *d) {
  s_step++;
  if (s_step == 1) {
    memset(&N, 0, sizeof N);
    copy(N.key, "a1", sizeof N.key);
    copy(N.title, "The Expanse", sizeof N.title);
    copy(N.sub, "S2:E5 Home", sizeof N.sub);
    N.state = 1; N.pos = 1567; N.dur = 2622; N.vol = 72; N.flags = 2; N.at = time(NULL);
    window_stack_push(s_remote_w, false);
  } else if (s_step <= 4) {
    s_mode = s_step - 1;
    if (s_step == 2) { N.state = 2; }
    s_toast_until = 0;
    layer_mark_dirty(s_remote_l);
  } else if (s_step == 5) {
    window_stack_pop(false);
    s_np = 0; s_status = 1;
    copy(s_status_text, "Open Anemone\xe2\x80\x99s settings in the Pebble app to connect your Jellyfin server.", sizeof s_status_text);
    menu_layer_reload_data(s_list_m);
  }
  if (s_step < 5) app_timer_register(10000, demo_next, NULL);
}
#endif

// ---------------------------------------------------------------------------------------------------------------

static void init(void) {
  F14 = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  F14B = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  F18B = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  F24B = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);

  s_list_w = window_create();
  Layer *root = window_get_root_layer(s_list_w);
  GRect b = layer_get_bounds(root);
  s_big = b.size.w >= 200;
  s_list_m = menu_layer_create(b);
  menu_layer_set_callbacks(s_list_m, NULL, (MenuLayerCallbacks){ .get_num_sections = ls_secs, .get_num_rows = ls_rows,
    .get_cell_height = ls_h, .get_header_height = ls_hh, .draw_header = ls_header, .draw_row = ls_row, .select_click = ls_select });
#ifdef PBL_COLOR
  menu_layer_set_highlight_colors(s_list_m, GColorVividViolet, GColorWhite);
#endif
#ifdef PBL_ROUND
  menu_layer_set_center_focused(s_list_m, false);  // keep the Anemone header on screen
#endif
  menu_layer_set_click_config_onto_window(s_list_m, s_list_w);
  layer_add_child(root, menu_layer_get_layer(s_list_m));

  s_remote_w = window_create();
  window_set_window_handlers(s_remote_w, (WindowHandlers){ .disappear = remote_disappear });
  Layer *rr = window_get_root_layer(s_remote_w);
  s_remote_l = layer_create(layer_get_bounds(rr));
  layer_set_update_proc(s_remote_l, remote_draw);
  layer_add_child(rr, s_remote_l);
  window_set_click_config_provider(s_remote_w, remote_clicks);

  app_message_register_inbox_received(inbox);
  app_message_open(1024, 64);   // room for 8 players with long names
  tick_timer_service_subscribe(SECOND_UNIT, tick);

  window_stack_push(s_list_w, false);
#ifdef AN_DEMO
  demo_players();
  menu_layer_reload_data(s_list_m);
  menu_layer_set_selected_index(s_list_m, MenuIndex(0, 0), MenuRowAlignBottom, false);
  app_timer_register(10000, demo_next, NULL);
#endif
}

int main(void) {
  init();
  app_event_loop();
}
