#include "camper_energy.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace esphome::camper_energy {

using tessera::Font;
namespace ui = tessera::ui;

// The circles of the flow, drawn the way Tessera's own energy card draws a house (docs/ENERGY.md of Tessera):
//
//          [extras]   SOLAR      DEV 1      DEV 3
//          SHORE                 HOME       REST / DEV 5th place
//          ALTERNATOR BATTERY    DEV 2      DEV 4
//
// The sources join the camper from the left, solar from above and the battery from below; the consumers leave it to
// the right. A column of its own right of the camper only when more than two consumers are drawn.
enum Node : uint8_t { SOLAR, SHORE, ALTERNATOR, BATTERY, HOME, DEV1, DEV2, DEV3, DEV4, REST, NODES };
static constexpr int SOURCES = 4;   // SOLAR .. BATTERY: a line each into the camper
static constexpr int DEVICES = 4;   // DEV1 .. DEV4
static const char *const ENTITY_KEY[NODES] = {"solar",   "shore",   "alternator", "battery", "home",
                                              "device1", "device2", "device3",    "device4", ""};

// Icons of Tessera's fixed set (screen_manager/app/tile_icons.py).
static constexpr uint32_t ICON_SOLAR = 0xF0A72;        // solar-power
static constexpr uint32_t ICON_SHORE = 0xF06A5;        // power-plug
static constexpr uint32_t ICON_CAR = 0xF010B;          // car: the alternator
static constexpr uint32_t ICON_CAR_BATTERY = 0xF010C;  // car-battery: a DC-DC charger
static constexpr uint32_t ICON_FLASH = 0xF0241;        // flash: a generator
static constexpr uint32_t ICON_BOLT = 0xF140B;         // lightning-bolt: another source
static constexpr uint32_t ICON_HOME = 0xF02DC;         // home: the middle when the screen lacks rv-truck
// rv-truck, the camper, for the middle. It is not in Tessera's fixed set: a screen has it once it is chosen under
// Screen settings, Icons. The tile asks the icon font whether it has it (ui::covers) and else shows the house.
static constexpr uint32_t ICON_CAMPER = 0xF11D4;
static constexpr uint32_t ICON_REST = 0xF01D8;         // dots-horizontal: what no consumer's sensor measures
static constexpr uint32_t ICON_CHEVRON = 0xF0142;      // chevron-right: the arrow on a line, turned its way
static constexpr uint32_t ICON_ARROW_DOWN = 0xF0045;   // into the battery: charging
static constexpr uint32_t ICON_ARROW_UP = 0xF005D;     // out of the battery: discharging
static constexpr uint32_t ICON_ARROW_LEFT = 0xF004D;   // from the shore: what comes in
static constexpr uint32_t ICON_ARROW_RIGHT = 0xF0054;  // to the shore: what goes back
static constexpr uint32_t ICON_BATTERY_FULL = 0xF0079;
static constexpr uint32_t ICON_BATTERY_10 = 0xF007A;   // battery-10 ... battery-90 follow one by one
static constexpr uint32_t ICON_BATTERY_EMPTY = 0xF008E;
static constexpr uint32_t ICON_BATTERY_CHARGING = 0xF0084;

// A consumer's icon by its choice in the inspector.
struct DeviceIcon {
  const char *value;
  uint32_t glyph;
};
static const DeviceIcon DEVICE_ICONS[] = {
    {"power-socket-eu", 0xF07E7}, {"fridge", 0xF0290}, {"radiator", 0xF0438}, {"water-boiler", 0xF0F92},
    {"lightbulb", 0xF0335},       {"television", 0xF0502}, {"fan", 0xF0210},
};

static constexpr float PI_F = 3.14159265f;
static constexpr int EXTRAS = 2;
static constexpr int MAX_ROWS = NODES + EXTRAS;
static constexpr int MAX_POINTS = 16;  // a line of three turns, each a quarter circle of four steps
static constexpr int ARC_STEPS = 4;
static constexpr int LINES_IN = 3;     // the most lines of text inside a circle (the battery: charge, in, out)

static void copy(char *to, size_t room, const char *from) {
  strncpy(to, from ? from : "", room - 1);
  to[room - 1] = '\0';
}

// A number from a state: "12.5", "12,5" or a number; false for "unavailable", "unknown" and "".
static bool number_of(const char *text, float &out) {
  if (!text || !*text) return false;
  char buffer[24];
  copy(buffer, sizeof(buffer), text);
  for (char *c = buffer; *c; c++)
    if (*c == ',') *c = '.';
  char *end = nullptr;
  out = strtof(buffer, &end);
  return end != buffer && std::isfinite(out);
}

// A power in watts from a state and its unit: kW and MW scaled, mW too.
static bool watts_of(JsonObjectConst entity, float &out) {
  if (entity.isNull()) return false;
  if (!number_of(entity["state"] | "", out)) return false;
  const char *unit = entity["attributes"]["unit_of_measurement"] | "";
  if (unit[0] == 'k' || unit[0] == 'K') out *= 1000.0f;
  else if (unit[0] == 'M') out *= 1000000.0f;
  else if (unit[0] == 'm') out /= 1000.0f;
  return true;
}

// A plain part: no style of LVGL's own, takes no taps (they go to the card), never scrolls.
static lv_obj_t *part(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

static void shown(lv_obj_t *o, bool on) {
  if (!o) return;
  if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// A label of one line, centred in a box of this size at this place.
static lv_obj_t *centred(lv_obj_t *parent, Font font, int x, int y, int w) {
  lv_obj_t *l = ui::label(parent, font, theme::INK);
  lv_obj_set_width(l, std::max(1, w));
  lv_obj_set_pos(l, x, y);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  return l;
}

struct Pt {
  float x, y;
};

// A line between circles: its corners as they are drawn (each turn a quarter circle), and where its arrow sits.
struct Path {
  lv_point_precise_t points[MAX_POINTS]{};
  int count = 0;
  float arrow_x = 0, arrow_y = 0, arrow_angle = 0;  // the middle of its longest straight part, pointing along it
  bool arrow_room = false;
};

// The points of a line through these corners, every turn rounded with a quarter circle of up to `radius`, and the
// place of its arrow on the longest straight part. The way the corners are given is the way the arrow points.
static void build(Path &path, const Pt *corners, int n, float radius, float arrow_size) {
  path.count = 0;
  auto add = [&](float x, float y) {
    if (path.count < MAX_POINTS)
      path.points[path.count++] = {static_cast<lv_value_precise_t>(x), static_cast<lv_value_precise_t>(y)};
  };
  // The longest straight part, for the arrow.
  float longest = -1;
  for (int i = 0; i + 1 < n; i++) {
    const float dx = corners[i + 1].x - corners[i].x, dy = corners[i + 1].y - corners[i].y;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length > longest) {
      longest = length;
      path.arrow_x = (corners[i].x + corners[i + 1].x) / 2;
      path.arrow_y = (corners[i].y + corners[i + 1].y) / 2;
      path.arrow_angle = std::atan2(dy, dx) * 180.0f / PI_F;
    }
  }
  path.arrow_room = longest >= 2 * arrow_size;
  add(corners[0].x, corners[0].y);
  for (int i = 1; i + 1 < n; i++) {
    const Pt a = corners[i - 1], b = corners[i], c = corners[i + 1];
    const float l1 = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    const float l2 = std::sqrt((c.x - b.x) * (c.x - b.x) + (c.y - b.y) * (c.y - b.y));
    const float r = std::min(radius, std::min(l1, l2) / 2);
    if (r < 1 || l1 < 1 || l2 < 1) {
      add(b.x, b.y);
      continue;
    }
    // Where the turn starts and ends, and its quarter circle between (the turns are right angles).
    const float ux1 = (b.x - a.x) / l1, uy1 = (b.y - a.y) / l1, ux2 = (c.x - b.x) / l2, uy2 = (c.y - b.y) / l2;
    const Pt s = {b.x - ux1 * r, b.y - uy1 * r}, e = {b.x + ux2 * r, b.y + uy2 * r};
    const Pt centre = {s.x + ux2 * r, s.y + uy2 * r};
    const float a0 = std::atan2(s.y - centre.y, s.x - centre.x), a1 = std::atan2(e.y - centre.y, e.x - centre.x);
    float sweep = a1 - a0;
    while (sweep > PI_F) sweep -= 2 * PI_F;
    while (sweep < -PI_F) sweep += 2 * PI_F;
    for (int k = 0; k <= ARC_STEPS; k++) {
      const float t = a0 + sweep * k / ARC_STEPS;
      add(centre.x + r * std::cos(t), centre.y + r * std::sin(t));
    }
  }
  add(corners[n - 1].x, corners[n - 1].y);
}

class FlowTile : public tessera::Tile {
 public:
  explicit FlowTile(CamperEnergy *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    for (int i = 0; i < NODES; i++) chosen_[i] = i != REST && (c.options[ENTITY_KEY[i]] | "")[0] != '\0';
    soc_chosen_ = (c.options["soc"] | "")[0] != '\0';
    extra_chosen_[0] = (c.options["extra1"] | "")[0] != '\0';
    extra_chosen_[1] = (c.options["extra2"] | "")[0] != '\0';
    invert_shore_ = c.options["invert_shore"] | false;
    discharge_positive_ = strcmp(c.options["battery_sign"] | "charge_positive", "discharge_positive") == 0;
    copy(source_kind_, sizeof(source_kind_), c.options["alternator_kind"] | "alternator");
    deadband_ = std::max(0.0f, c.options["deadband"] | 5.0f);
    bool any_device = false;
    for (int d = 0; d < DEVICES; d++) {
      static const char *const ICON_KEY[DEVICES] = {"device1_icon", "device2_icon", "device3_icon", "device4_icon"};
      device_icon_[d] = DEVICE_ICONS[0].glyph;
      const char *pick = c.options[ICON_KEY[d]] | "power-socket-eu";
      for (const DeviceIcon &icon : DEVICE_ICONS)
        if (!strcmp(icon.value, pick)) device_icon_[d] = icon.glyph;
      any_device = any_device || chosen_[DEV1 + d];
    }
    chosen_[REST] = any_device && (c.options["show_rest"] | true);
    const char *view = c.options["view"] | "auto";
    const char *decimal = plugin_->text("decimal");
    decimal_ = (decimal && *decimal) ? decimal[0] : '.';

    width_ = c.width;
    height_ = c.height;
    bool flow = strcmp(view, "list") != 0;
    if (flow) flow = layout_flow(c.parent, strcmp(view, "flow") == 0);
    if (!flow) layout_list(c.parent);
    flow_ = flow;
    show();
  }

  void on_state(JsonObjectConst data) override {
    JsonObjectConst entities = data["entities"];
    for (int i = 0; i < NODES; i++) {
      has_[i] = i != REST && chosen_[i] && watts_of(entities[ENTITY_KEY[i]], watts_[i]);
      name_[i][0] = '\0';
      if (i >= DEV1 && i <= DEV4 && chosen_[i]) copy(name_[i], sizeof(name_[i]), entities[ENTITY_KEY[i]]["name"] | "");
    }
    has_soc_ = soc_chosen_ && number_of(entities["soc"]["state"] | "", soc_);
    static const char *const EXTRA_KEY[EXTRAS] = {"extra1", "extra2"};
    for (int i = 0; i < EXTRAS; i++) {
      extra_name_[i][0] = extra_value_[i][0] = '\0';
      if (!extra_chosen_[i]) continue;
      JsonObjectConst e = entities[EXTRA_KEY[i]];
      if (e.isNull()) continue;
      copy(extra_name_[i], sizeof(extra_name_[i]), e["name"] | "");
      extra_text(e, extra_value_[i], sizeof(extra_value_[i]));
    }
    show();
  }

  void on_theme() override { paint(); }

 protected:
  // ---- The flow ----
  // False when the tile is too small for it (and `must` is not set): then the list takes its place.
  bool layout_flow(lv_obj_t *parent, bool must) {
    // Where the consumers go: right of the camper above and below it, then a column of their own.
    slots_ = 0;
    for (int i = DEV1; i <= REST; i++)
      if (chosen_[i]) slot_node_[slots_++] = i;
    const int columns = slots_ > 2 ? 4 : 3;

    const int gap = std::max(2, ui::px(4));
    const int least_line = ui::mm(3);
    const Font name_font = Font::BODY;
    const int nh = ui::line_height(name_font);
    const int pitch = width_ / columns;
    int d = std::min((height_ - 3 * nh - 3 * gap - 2 * least_line) / 3, pitch - 2 * least_line);
    d = std::min(d, ui::mm(28));
    if (d < ui::mm(10) && !must) return false;
    d = std::max(d, ui::px(24));
    d_ = d;
    const int r = d / 2;
    ring_ = std::max(2, ui::px(3));

    // The rows: names above the top row and under the others (the camper has none, but the shore and the rest beside
    // it have), so the gap under the middle row holds a line of names more than the gap above it.
    const int spare = std::max(0, height_ - 3 * d - 3 * (nh + gap)) / 2;
    const int top = nh + gap + r;
    const int mid = top + r + spare + r;
    const int bottom = mid + r + spare + nh + gap + r;
    const int row_y[3] = {top, mid, bottom};
    int col_x[4];
    for (int k = 0; k < columns; k++) col_x[k] = pitch * k + pitch / 2;

    cx_[SOLAR] = col_x[1], cy_[SOLAR] = row_y[0];
    cx_[SHORE] = col_x[0], cy_[SHORE] = row_y[1];
    cx_[ALTERNATOR] = col_x[0], cy_[ALTERNATOR] = row_y[2];
    cx_[BATTERY] = col_x[1], cy_[BATTERY] = row_y[2];
    cx_[HOME] = col_x[2], cy_[HOME] = row_y[1];
    static const int SLOT_COL[5] = {2, 2, 3, 3, 3}, SLOT_ROW[5] = {0, 2, 0, 2, 1};
    for (int s = 0; s < slots_; s++) {
      cx_[slot_node_[s]] = col_x[SLOT_COL[s]];
      cy_[slot_node_[s]] = row_y[SLOT_ROW[s]];
      slot_of_[slot_node_[s]] = s;
    }

    // Fonts inside a circle: the value in BODY_LARGE where it fits, the icon in the tile's icon font where it fits.
    const int inner_w = d - 2 * ring_ - 2 * gap;
    value_font_ = ui::text_width("8,88 kW", Font::BODY_LARGE) <= inner_w * 8 / 10 &&
                          ui::line_height(Font::ICON) + 3 * ui::line_height(Font::BODY_LARGE) <= d - 2 * ring_
                      ? Font::BODY_LARGE
                      : Font::BODY;
    const int vh = ui::line_height(value_font_);
    icon_font_ = ui::line_height(Font::ICON) + vh <= (d - 2 * ring_) * 8 / 10 ? Font::ICON : Font::ICON_SMALL;
    const int ih = ui::line_height(icon_font_), sh = ui::line_height(Font::ICON_SMALL);
    home_icon_ = ui::covers(ui::icon(ICON_CAMPER), icon_font_) ? ICON_CAMPER : ICON_HOME;
    // Both ways in the battery and the shore when three lines (the battery: its charge, in, out) fit under the icon
    // and an arrow beside a value fits across; else their one value that flows.
    both_ways_ = std::max(sh, vh) * 3 + std::min(ih, sh) <= (d - 2 * ring_) * 9 / 10 &&
                 sh + ui::text_width("8,88 kW", value_font_) <= inner_w;

    // The lines first, so the circles lie over their ends.
    const float o = std::max<float>(ring_ * 2 + 2, ui::px(7));  // how far apart the lines into the camper run
    const float edge = r + gap;
    const float arrow_size = sh;
    auto entry = [&](float dy, int side) {  // where a line meets the camper's circle at this height, left or right
      const float dx = std::sqrt(std::max(0.0f, r * r - dy * dy));
      return cx_[HOME] + side * (dx + gap);
    };
    const float mid_f = cy_[HOME];
    for (int i = 0; i < NODES; i++) {
      if (i == HOME || !chosen_[i]) continue;
      Pt p[4];
      int n = 0;
      const float x = cx_[i], y = cy_[i];
      switch (i) {
        case SHORE:
          p[n++] = {x + edge, y};
          p[n++] = {entry(0, -1), mid_f};
          break;
        case SOLAR:
          p[n++] = {x, y + edge};
          p[n++] = {x, mid_f - o};
          p[n++] = {entry(-o, -1), mid_f - o};
          break;
        case BATTERY:
          p[n++] = {x, y - edge};
          p[n++] = {x, mid_f + o};
          p[n++] = {entry(o, -1), mid_f + o};
          break;
        case ALTERNATOR: {
          const float between = (col_x[0] + col_x[1]) / 2.0f;
          p[n++] = {x + edge, y};
          p[n++] = {between, y};
          p[n++] = {between, mid_f + 2 * o};
          p[n++] = {entry(std::min<float>(2 * o, r - 2), -1), mid_f + 2 * o};
          break;
        }
        default: {  // a consumer: from the camper out to it
          const int s = slot_of_[i];
          if (s == 0) {
            p[n++] = {static_cast<float>(cx_[HOME]), mid_f - edge};
            p[n++] = {x, y + edge};
          } else if (s == 1) {
            p[n++] = {static_cast<float>(cx_[HOME]), mid_f + edge};
            p[n++] = {x, y - edge};
          } else if (s == 4) {
            p[n++] = {entry(0, 1), mid_f};
            p[n++] = {x - edge, y};
          } else {
            const float between = (col_x[2] + col_x[3]) / 2.0f, dy = s == 2 ? -o : o;
            p[n++] = {entry(dy, 1), mid_f + dy};
            p[n++] = {between, mid_f + dy};
            p[n++] = {between, y};
            p[n++] = {x - edge, y};
          }
        }
      }
      build(paths_[i], p, n, ui::mm(3), arrow_size);
      lines_[i] = lv_line_create(parent);
      lv_obj_remove_flag(lines_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_line_set_points(lines_[i], paths_[i].points, paths_[i].count);
      lv_obj_set_pos(lines_[i], 0, 0);
      lv_obj_set_style_line_width(lines_[i], std::max(2, ring_ - 1), 0);
      lv_obj_set_style_line_rounded(lines_[i], true, 0);
      if (paths_[i].arrow_room) {
        const int a = static_cast<int>(arrow_size);
        arrows_[i] = centred(parent, Font::ICON_SMALL, static_cast<int>(paths_[i].arrow_x) - a / 2,
                             static_cast<int>(paths_[i].arrow_y) - a / 2, a);
        lv_obj_set_height(arrows_[i], a);
        ui::set_text(arrows_[i], ui::icon(ICON_CHEVRON));
      }
    }

    // The circles: icon and value inside, the name over the top row and under the others.
    for (int i = 0; i < NODES; i++) {
      if (i != HOME && !chosen_[i]) continue;
      const int x = cx_[i], y = cy_[i];
      circles_[i] = part(parent);
      lv_obj_set_size(circles_[i], d, d);
      lv_obj_set_pos(circles_[i], x - r, y - r);
      lv_obj_set_style_radius(circles_[i], LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_border_width(circles_[i], ring_, 0);
      lv_obj_set_style_bg_opa(circles_[i], LV_OPA_COVER, 0);

      const bool two_way = both_ways_ && (i == BATTERY || i == SHORE);
      // The lines of text under the icon: one value; the shore in and out; the battery in and out (its charge beside
      // its icon).
      const int lines = two_way ? 2 : 1;
      const int row_h = two_way ? std::max(sh, vh) : vh;
      const int head = two_way && i == BATTERY ? std::max(sh, vh) : ih;
      const int content = head + lines * row_h;
      int ty = y - content / 2;
      if (two_way && i == BATTERY) {
        // The battery's icon with its charge beside it, as Home Assistant's energy card puts it.
        const int sw = ui::text_width("100 %", value_font_);
        const int left = x - (sh + sw) / 2;
        icons_[i] = ui::label(parent, Font::ICON_SMALL, theme::INK);
        lv_obj_set_size(icons_[i], sh, sh);
        lv_obj_set_pos(icons_[i], left, ty + (head - sh) / 2);
        soc_inner_ = ui::label(parent, value_font_, theme::INK);
        lv_obj_set_width(soc_inner_, sw);
        lv_obj_set_pos(soc_inner_, left + sh, ty + (head - vh) / 2);
      } else {
        icons_[i] = centred(parent, icon_font_, x - r, ty, d);
        lv_obj_set_height(icons_[i], ih);
      }
      ty += head;
      if (two_way) {
        const int vw = ui::text_width("8,88 kW", value_font_);
        const int left = x - (sh + vw) / 2;
        for (int k = 0; k < 2; k++) {
          way_arrow_[i == BATTERY][k] = ui::label(parent, Font::ICON_SMALL, theme::INK);
          lv_obj_set_size(way_arrow_[i == BATTERY][k], sh, sh);
          lv_obj_set_pos(way_arrow_[i == BATTERY][k], left, ty + (row_h - sh) / 2);
          way_value_[i == BATTERY][k] = ui::label(parent, value_font_, theme::INK);
          lv_obj_set_width(way_value_[i == BATTERY][k], vw);
          lv_obj_set_pos(way_value_[i == BATTERY][k], left + sh, ty + (row_h - vh) / 2);
          ty += row_h;
        }
      } else {
        values_[i] = centred(parent, value_font_, x - r + ring_, ty, d - 2 * ring_);
      }
      if (i != HOME) {
        const int ny = y == row_y[0] ? y - r - gap - nh : y + r + gap;
        names_[i] = centred(parent, name_font, x - pitch / 2 + gap, ny, pitch - 2 * gap);
      }
    }
    // Without both ways, the battery's charge under its value: in the name line, "Batterie · 78 %".

    // The two values of one's own in the free corner over the shore: the name over the value.
    const int corner_h = row_y[1] - r - gap;  // down to the shore's circle
    const int corner_w = pitch - 2 * gap;  // the shore's column, clear of the solar's name
    const int pair = nh + vh;
    int y = 0;
    for (int i = 0; i < EXTRAS; i++) {
      if (!extra_chosen_[i] || y + pair > corner_h || corner_w < ui::mm(10)) continue;
      extra_names_[i] = ui::label(parent, name_font, theme::MUTED);
      lv_obj_set_width(extra_names_[i], corner_w);
      lv_obj_set_pos(extra_names_[i], 0, y);
      extra_values_[i] = ui::label(parent, value_font_, theme::INK);
      lv_obj_set_width(extra_values_[i], corner_w);
      lv_obj_set_pos(extra_values_[i], 0, y + nh);
      y += pair + gap;
    }
    return true;
  }

  // ---- The list: a row for every chosen value, the name left and the value right. ----
  void layout_list(lv_obj_t *parent) {
    rows_ = 0;
    for (int i = 0; i < NODES; i++)
      if (chosen_[i] || i == HOME) row_kind_[rows_++] = i;
    for (int i = 0; i < EXTRAS; i++)
      if (extra_chosen_[i]) row_kind_[rows_++] = NODES + i;
    list_font_ = Font::BODY;
    int lh = ui::line_height(Font::BODY_LARGE);
    if (rows_ * lh <= height_) list_font_ = Font::BODY_LARGE;
    else lh = ui::line_height(Font::BODY);
    const int fit = std::max(1, height_ / std::max(1, lh));
    rows_ = std::min(rows_, fit);
    const int top = std::max(0, (height_ - rows_ * lh) / 2);
    const int name_w = width_ * 45 / 100;
    for (int r = 0; r < rows_; r++) {
      row_names_[r] = ui::label(parent, list_font_, theme::MUTED);
      lv_obj_set_width(row_names_[r], name_w);
      lv_obj_set_pos(row_names_[r], 0, top + r * lh);
      row_values_[r] = ui::label(parent, list_font_, theme::INK);
      lv_obj_set_width(row_values_[r], width_ - name_w);
      lv_obj_set_pos(row_values_[r], name_w, top + r * lh);
      lv_obj_set_style_text_align(row_values_[r], LV_TEXT_ALIGN_RIGHT, 0);
    }
  }

  // ---- What the values mean ----
  // The power each source puts into the camper, in watts: positive into it, negative out of it (the battery charging,
  // power going back to the shore).
  bool inflow(int i, float &out) const {
    if (!has_[i]) return false;
    const float w = watts_[i];
    switch (i) {
      case SOLAR:
      case ALTERNATOR: out = std::max(0.0f, w); break;
      case SHORE: out = invert_shore_ ? -w : w; break;
      case BATTERY: out = discharge_positive_ ? w : -w; break;
      default: out = w;
    }
    return true;
  }

  // What the camper uses: its own sensor, else what flows in from every source together.
  bool consumption(float &out) const {
    if (has_[HOME]) {
      out = std::max(0.0f, watts_[HOME]);
      return true;
    }
    bool any = false;
    float sum = 0;
    for (int i = 0; i < SOURCES; i++) {
      float in;
      if (inflow(i, in)) {
        sum += in;
        any = true;
      }
    }
    out = std::max(0.0f, sum);
    return any;
  }

  // What a consumer takes, in watts; the rest is what the camper uses beyond the chosen consumers.
  bool drawn(int i, float &out) const {
    if (i == REST) {
      float use;
      if (!consumption(use)) return false;
      for (int d = DEV1; d <= DEV4; d++)
        if (has_[d]) use -= std::max(0.0f, watts_[d]);
      out = std::max(0.0f, use);
      return true;
    }
    if (!has_[i]) return false;
    out = std::max(0.0f, watts_[i]);
    return true;
  }

  // The value a circle shows: what flows in from a source, what a consumer takes, what the camper uses.
  bool value(int i, float &out) const {
    if (i == HOME) return consumption(out);
    if (i < SOURCES) return inflow(i, out);
    return drawn(i, out);
  }

  // Along its line: +1 the way the line is drawn (into the camper from a source, out to a consumer), -1 the other
  // way (the battery charging, power back to the shore), 0 quiet.
  int direction(int i) const {
    float v;
    if (i == HOME || !value(i, v)) return 0;
    return v > deadband_ ? 1 : v < -deadband_ ? -1 : 0;
  }

  // "345 W", "1,23 kW", "12,5 kW", in the screen's own decimal sign.
  std::string power(float w) const {
    const float a = std::fabs(w);
    char text[24];
    if (a < 1000.0f) snprintf(text, sizeof(text), "%.0f W", a);
    else if (a < 10000.0f) snprintf(text, sizeof(text), "%.2f kW", a / 1000.0f);
    else snprintf(text, sizeof(text), "%.1f kW", a / 1000.0f);
    for (char *c = text; *c; c++)
      if (*c == '.') *c = decimal_;
    return text;
  }

  // A value of one's own: a number with at most one decimal and its unit, else the state as it is.
  void extra_text(JsonObjectConst e, char *out, size_t room) const {
    const char *state = e["state"] | "";
    const char *unit = e["attributes"]["unit_of_measurement"] | "";
    float v;
    if (number_of(state, v)) {
      const bool whole = std::fabs(v) >= 100.0f || std::fabs(v - std::round(v)) < 0.05f;
      snprintf(out, room, whole ? "%.0f%s%s" : "%.1f%s%s", v, *unit ? " " : "", unit);
      for (char *c = out; *c; c++)
        if (*c == '.') *c = decimal_;
    } else if (!strcmp(state, "unavailable") || !strcmp(state, "unknown") || !*state) {
      copy(out, room, "–");
    } else {
      copy(out, room, state);
    }
  }

  const char *source_word() const {
    if (!strcmp(source_kind_, "booster")) return plugin_->text("booster");
    if (!strcmp(source_kind_, "generator")) return plugin_->text("generator");
    if (!strcmp(source_kind_, "other")) return plugin_->text("other");
    return plugin_->text("alternator");
  }

  uint32_t source_icon() const {
    if (!strcmp(source_kind_, "booster")) return ICON_CAR_BATTERY;
    if (!strcmp(source_kind_, "generator")) return ICON_FLASH;
    if (!strcmp(source_kind_, "other")) return ICON_BOLT;
    return ICON_CAR;
  }

  uint32_t battery_icon() const {
    if (direction(BATTERY) < 0) return ICON_BATTERY_CHARGING;
    if (!has_soc_) return ICON_BATTERY_FULL;
    if (soc_ >= 95.0f) return ICON_BATTERY_FULL;
    if (soc_ < 5.0f) return ICON_BATTERY_EMPTY;
    const int step = std::min(8, std::max(0, static_cast<int>((soc_ + 5.0f) / 10.0f) - 1));
    return ICON_BATTERY_10 + step;
  }

  uint32_t node_icon(int i) const {
    switch (i) {
      case SOLAR: return ICON_SOLAR;
      case SHORE: return ICON_SHORE;
      case ALTERNATOR: return source_icon();
      case BATTERY: return battery_icon();
      case HOME: return home_icon_;
      case REST: return ICON_REST;
      default: return device_icon_[i - DEV1];
    }
  }

  std::string soc_text() const {
    char text[12];
    snprintf(text, sizeof(text), "%.0f %%", std::min(100.0f, std::max(0.0f, soc_)));
    return text;
  }

  const char *node_name(int i) const {
    switch (i) {
      case SOLAR: return plugin_->text("solar");
      case SHORE: return plugin_->text("shore");
      case ALTERNATOR: return source_word();
      case BATTERY: return plugin_->text("battery");
      case HOME: return plugin_->text("home");
      case REST: return plugin_->text("rest");
      default: return name_[i][0] ? name_[i] : "–";
    }
  }

  // The words of a value for the list: "lädt 180 W · 78 %", "Bezug 230 W".
  std::string row_value(int i) const {
    float v;
    if (!value(i, v)) return "–";
    const int dir = direction(i);
    std::string text = power(v);
    if (i == BATTERY) {
      const char *word = dir > 0 ? plugin_->text("discharging") : dir < 0 ? plugin_->text("charging") : plugin_->text("idle");
      text = std::string(word) + " " + text;
      if (has_soc_) text += " · " + soc_text();
    } else if (i == SHORE && dir != 0) {
      text = std::string(plugin_->text(dir > 0 ? "import" : "export")) + " " + text;
    }
    return text;
  }

  // Every text and icon, then the colours.
  void show() {
    if (!flow_) {
      for (int r = 0; r < rows_; r++) {
        const int kind = row_kind_[r];
        if (kind < NODES) {
          ui::set_text(row_names_[r], node_name(kind));
          ui::set_text(row_values_[r], row_value(kind));
        } else {
          const int e = kind - NODES;
          ui::set_text(row_names_[r], extra_name_[e][0] ? extra_name_[e] : "–");
          ui::set_text(row_values_[r], extra_value_[e][0] ? extra_value_[e] : "–");
        }
      }
      paint();
      return;
    }
    for (int i = 0; i < NODES; i++) {
      if (!circles_[i]) continue;
      ui::set_text(icons_[i], ui::icon(node_icon(i)));
      float v;
      const bool known = value(i, v);
      if (values_[i]) ui::set_text(values_[i], known ? power(v) : "–");
      if (names_[i]) {
        std::string name = node_name(i);
        if (i == BATTERY && soc_chosen_ && !soc_inner_) name += " · " + (has_soc_ ? soc_text() : std::string("–"));
        ui::set_text(names_[i], name);
      }
    }
    if (soc_inner_) ui::set_text(soc_inner_, has_soc_ ? soc_text() : "–");
    // Both ways: the shore's in (left arrow) and out (right arrow); the battery's in (down arrow, charging) and out
    // (up arrow, discharging). The one that does not flow shows 0 W.
    for (int b = 0; b < 2; b++) {
      if (!way_value_[b][0]) continue;
      const int i = b ? BATTERY : SHORE;
      float v;
      const bool known = value(i, v);
      // [0] what comes into the camper from it, [1] what goes into it from the camper.
      const float into_camper = known ? std::max(0.0f, v) : 0, into_it = known ? std::max(0.0f, -v) : 0;
      const uint32_t glyph[2] = {b ? ICON_ARROW_UP : ICON_ARROW_LEFT, b ? ICON_ARROW_DOWN : ICON_ARROW_RIGHT};
      // The battery lists charging first, as Home Assistant's card does; the shore what comes in first.
      const int order[2] = {b ? 1 : 0, b ? 0 : 1};
      for (int k = 0; k < 2; k++) {
        const int which = order[k];
        ui::set_text(way_arrow_[b][k], ui::icon(glyph[which]));
        ui::set_text(way_value_[b][k], known ? power(which == 0 ? into_camper : into_it) : "–");
      }
    }
    for (int i = 0; i < NODES; i++) {
      if (!arrows_[i]) continue;
      const int dir = direction(i);
      shown(arrows_[i], dir != 0);
      if (dir != 0) ui::rotate(arrows_[i], dir > 0 ? paths_[i].arrow_angle : paths_[i].arrow_angle + 180.0f);
    }
    for (int i = 0; i < EXTRAS; i++) {
      if (!extra_names_[i]) continue;
      ui::set_text(extra_names_[i], extra_name_[i]);
      ui::set_text(extra_values_[i], extra_value_[i][0] ? extra_value_[i] : "–");
    }
    paint();
  }

  // A circle's own colour, and its line's while power flows: Home Assistant's energy colours.
  lv_color_t node_color(int i, int dir) const {
    switch (i) {
      case SOLAR: return ui::color(theme::ENERGY_SOLAR);
      case SHORE: return ui::color(dir < 0 ? theme::ENERGY_RETURN : theme::ENERGY_GRID);
      case ALTERNATOR: return ui::color(theme::CHART_3);
      case BATTERY: return ui::color(dir < 0 ? theme::ENERGY_BATTERY_IN : theme::ENERGY_BATTERY_OUT);
      case HOME: return ui::color(theme::INK);
      case DEV1: return ui::color(theme::ENERGY_DEVICE_1);
      case DEV2: return ui::color(theme::ENERGY_DEVICE_2);
      case DEV3: return ui::color(theme::ENERGY_DEVICE_3);
      case DEV4: return ui::color(theme::ENERGY_DEVICE_4);
      default: return ui::color(theme::ENERGY_REST);
    }
  }

  // Colours by role, again after a change of the look. A quiet line is a soft track; a flowing one has its colour.
  void paint() {
    if (!flow_) {
      for (int r = 0; r < rows_; r++) {
        ui::set_color(row_names_[r], theme::MUTED);
        ui::set_color(row_values_[r], theme::INK);
      }
      return;
    }
    const lv_color_t ground = ui::card_color();
    for (int i = 0; i < NODES; i++) {
      if (!circles_[i]) continue;
      const lv_color_t own = node_color(i, i == BATTERY || i == SHORE ? 1 : 0);
      lv_obj_set_style_border_color(circles_[i], own, 0);
      lv_obj_set_style_bg_color(circles_[i], lv_color_mix(own, ground, 28), 0);
      lv_obj_set_style_text_color(icons_[i], own, 0);
      float v;
      if (values_[i]) ui::set_color(values_[i], value(i, v) ? theme::INK : theme::MUTED);
      if (names_[i]) ui::set_color(names_[i], theme::MUTED);
    }
    if (soc_inner_) ui::set_color(soc_inner_, theme::INK);
    for (int b = 0; b < 2; b++)
      for (int k = 0; k < 2; k++) {
        if (!way_arrow_[b][k]) continue;
        // The battery's rows: [0] charging (into it), [1] discharging; the shore's: [0] in, [1] out.
        const bool toward_it = b ? k == 0 : k == 1;
        lv_obj_set_style_text_color(way_arrow_[b][k], node_color(b ? BATTERY : SHORE, toward_it ? -1 : 1), 0);
        ui::set_color(way_value_[b][k], theme::INK);
      }
    for (int i = 0; i < NODES; i++) {
      if (!lines_[i]) continue;
      const int dir = direction(i);
      const lv_color_t c = dir != 0 ? node_color(i, dir) : ui::color(theme::TRACK);
      lv_obj_set_style_line_color(lines_[i], c, 0);
      if (arrows_[i]) lv_obj_set_style_text_color(arrows_[i], c, 0);
    }
    for (int i = 0; i < EXTRAS; i++) {
      if (extra_names_[i]) ui::set_color(extra_names_[i], theme::MUTED);
      if (extra_values_[i]) ui::set_color(extra_values_[i], theme::INK);
    }
  }

  CamperEnergy *plugin_;
  // The options.
  bool chosen_[NODES]{}, soc_chosen_ = false, extra_chosen_[EXTRAS]{};
  bool invert_shore_ = false, discharge_positive_ = false;
  char source_kind_[16] = "alternator";
  uint32_t device_icon_[DEVICES]{};
  float deadband_ = 5.0f;
  char decimal_ = '.';
  // The values.
  bool has_[NODES]{}, has_soc_ = false;
  float watts_[NODES]{}, soc_ = 0;
  char name_[NODES][40]{};
  char extra_name_[EXTRAS][40]{}, extra_value_[EXTRAS][32]{};
  // The layout.
  int width_ = 0, height_ = 0, d_ = 0, ring_ = 2;
  bool flow_ = true, both_ways_ = false;
  Font value_font_ = Font::BODY, icon_font_ = Font::ICON, list_font_ = Font::BODY;
  uint32_t home_icon_ = ICON_HOME;  // the camper when the screen has its icon, else the house
  int cx_[NODES]{}, cy_[NODES]{};
  int slots_ = 0, slot_node_[5]{}, slot_of_[NODES]{};
  Path paths_[NODES];
  lv_obj_t *lines_[NODES]{}, *arrows_[NODES]{};
  lv_obj_t *circles_[NODES]{}, *icons_[NODES]{}, *values_[NODES]{}, *names_[NODES]{};
  lv_obj_t *soc_inner_{};
  lv_obj_t *way_arrow_[2][2]{}, *way_value_[2][2]{};  // [0] the shore, [1] the battery; two rows each
  lv_obj_t *extra_names_[EXTRAS]{}, *extra_values_[EXTRAS]{};
  int rows_ = 0, row_kind_[MAX_ROWS]{};
  lv_obj_t *row_names_[MAX_ROWS]{}, *row_values_[MAX_ROWS]{};
};

void CamperEnergy::setup() {
  add_tile("flow", [this]() { return new FlowTile(this); });
}

}  // namespace esphome::camper_energy
