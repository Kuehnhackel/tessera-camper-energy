#include "camper_energy.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace esphome::camper_energy {

using tessera::Font;
using tessera::Tone;
namespace ui = tessera::ui;

// The circles of the flow, drawn the way Tessera's own energy card draws a house (docs/ENERGY.md of Tessera):
//
//          [extras]   SOLAR      DEV 1
//          SHORE                 HOME       [DEV 2 / REST, when three consumers are drawn]
//          ALTERNATOR BATTERY    DEV 2
//
// The sources join the camper from the left, solar from above and the battery from below; the consumers leave it to
// the right. A column of its own right of the camper only when three consumers are drawn.
enum Node : uint8_t { SOLAR, SHORE, ALTERNATOR, BATTERY, HOME, DEV1, DEV2, REST, NODES };
static constexpr int SOURCES = 4;  // SOLAR .. BATTERY: a line each into the camper
static constexpr int DEVICES = 2;  // DEV1, DEV2
static const char *const ENTITY_KEY[NODES] = {"solar", "shore", "alternator", "battery", "home",
                                              "device1", "device2", ""};

// What a circle shows under its icon: one value; the shore or the battery both ways; the battery's voltage and
// current; the DC-DC charger's input and output voltage.
enum class Inner : uint8_t { SINGLE, WAYS, VOLT_AMP, VOLTS };

// Icons of Tessera's fixed set (screen_manager/app/tile_icons.py).
static constexpr uint32_t ICON_SOLAR = 0xF0A72;        // solar-power
static constexpr uint32_t ICON_SHORE = 0xF06A5;        // power-plug
static constexpr uint32_t ICON_POWERSTATION = 0xF1901; // home-battery: a power station in the shore's place
static constexpr uint32_t ICON_CAR = 0xF010B;          // car: the alternator
static constexpr uint32_t ICON_CAR_BATTERY = 0xF010C;  // car-battery: a DC-DC charger, and its input (the starter)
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
    {"power-socket-eu", 0xF07E7}, {"fridge", 0xF0290},      {"radiator", 0xF0438}, {"water-boiler", 0xF0F92},
    {"lightbulb", 0xF0335},       {"television", 0xF0502}, {"fan", 0xF0210},
};

// A DC-DC charger known by its voltages charges while its input says the engine runs.
static constexpr float ENGINE_ON_VOLTS = 13.3f;
// Under this power a line counts as quiet (grey, no arrow), and a power station as not delivering.
static constexpr float DEADBAND = 5.0f;
static constexpr float PI_F = 3.14159265f;
static constexpr int EXTRAS = 2;
static constexpr int MAX_ROWS = NODES + EXTRAS;
static constexpr int MAX_POINTS = 16;  // a line of three turns, each a quarter circle of four steps
static constexpr int ARC_STEPS = 4;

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

// A value in its base unit (W, V, A) from a state and its unit: k and M scaled up, m down.
static bool scaled_of(JsonObjectConst entity, float &out) {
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

// A label of one line, centred in a box of this width at this place.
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

static bool option_set(const tessera::TileContext &c, const char *key) { return (c.options[key] | "")[0] != '\0'; }

class FlowTile : public tessera::Tile {
 public:
  explicit FlowTile(CamperEnergy *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    for (int i = 0; i < NODES; i++) entity_[i] = i != REST && option_set(c, ENTITY_KEY[i]);
    soc_chosen_ = option_set(c, "soc");
    battery_v_chosen_ = option_set(c, "battery_voltage");
    battery_a_chosen_ = option_set(c, "battery_current");
    volts_in_chosen_ = option_set(c, "alternator_in_voltage");
    volts_out_chosen_ = option_set(c, "alternator_out_voltage");
    ps_chosen_ = option_set(c, "powerstation");
    // A switch (the power station's AC output, e.g. EcoFlow's "AC ports") tells by on or off whether it feeds the
    // camper; then the shore's sensor measures what comes in. A sensor gives the power station's own watts.
    ps_switch_ = ps_chosen_ && strncmp(c.options["powerstation"] | "", "sensor.", 7) != 0;
    copy(ps_entity_, sizeof(ps_entity_), c.options["powerstation"] | "");
    ps_toggle_ = !strncmp(ps_entity_, "switch.", 7) || !strncmp(ps_entity_, "input_boolean.", 14);
    extra_chosen_[0] = option_set(c, "extra1");
    extra_chosen_[1] = option_set(c, "extra2");
    // A circle is drawn when anything of it is chosen: the battery by its power, voltage, current or charge, the
    // DC-DC charger by its power or its voltages.
    for (int i = 0; i < NODES; i++) chosen_[i] = entity_[i];
    chosen_[BATTERY] = entity_[BATTERY] || battery_v_chosen_ || battery_a_chosen_ || soc_chosen_;
    chosen_[ALTERNATOR] = entity_[ALTERNATOR] || volts_in_chosen_ || volts_out_chosen_;
    chosen_[SHORE] = entity_[SHORE] || ps_chosen_;
    invert_shore_ = c.options["invert_shore"] | false;
    discharge_positive_ = strcmp(c.options["battery_sign"] | "charge_positive", "discharge_positive") == 0;
    copy(source_kind_, sizeof(source_kind_), c.options["alternator_kind"] | "alternator");
    bool any_device = false;
    for (int d = 0; d < DEVICES; d++) {
      static const char *const ICON_KEY[DEVICES] = {"device1_icon", "device2_icon"};
      device_icon_[d] = DEVICE_ICONS[0].glyph;
      const char *pick = c.options[ICON_KEY[d]] | "power-socket-eu";
      for (const DeviceIcon &icon : DEVICE_ICONS)
        if (!strcmp(icon.value, pick)) device_icon_[d] = icon.glyph;
      any_device = any_device || chosen_[DEV1 + d];
    }
    chosen_[REST] = any_device && (c.options["show_rest"] | true);
    // The charger's switch and the circle a tap on it toggles.
    copy(switch_entity_, sizeof(switch_entity_), c.options["charger_switch"] | "");
    const char *node = c.options["charger_node"] | "device2";
    switch_node_ = !strcmp(node, "shore") ? SHORE : !strcmp(node, "device1") ? DEV1 : DEV2;
    if (!switch_entity_[0] || !chosen_[switch_node_]) switch_node_ = -1;
    if (switch_node_ == SHORE && ps_toggle_) switch_node_ = -1;  // the circle on the left is the power station's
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
      has_[i] = entity_[i] && scaled_of(entities[ENTITY_KEY[i]], watts_[i]);
      name_[i][0] = '\0';
      if ((i == DEV1 || i == DEV2) && entity_[i]) copy(name_[i], sizeof(name_[i]), entities[ENTITY_KEY[i]]["name"] | "");
    }
    has_soc_ = soc_chosen_ && number_of(entities["soc"]["state"] | "", soc_);
    has_bv_ = battery_v_chosen_ && scaled_of(entities["battery_voltage"], battery_v_);
    has_ba_ = battery_a_chosen_ && scaled_of(entities["battery_current"], battery_a_);
    // A battery without a power sensor: its voltage times its current, counted the same way as its current.
    if (!entity_[BATTERY] && has_bv_ && has_ba_) {
      has_[BATTERY] = true;
      watts_[BATTERY] = battery_v_ * battery_a_;
    }
    has_ps_ = ps_chosen_ && !ps_switch_ && scaled_of(entities["powerstation"], ps_w_);
    ps_on_ = ps_switch_ && !strcmp(entities["powerstation"]["state"] | "", "on");
    has_vin_ = volts_in_chosen_ && scaled_of(entities["alternator_in_voltage"], volts_in_);
    has_vout_ = volts_out_chosen_ && scaled_of(entities["alternator_out_voltage"], volts_out_);
    switch_on_ = false;
    switch_known_ = false;
    if (switch_node_ >= 0) {
      const char *state = entities["charger_switch"]["state"] | "";
      switch_known_ = !strcmp(state, "on") || !strcmp(state, "off");
      switch_on_ = !strcmp(state, "on");
    }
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

  // A tap on the charger's circle (or its row of the list) toggles the charger's switch.
  // A tap on the circle on the left switches the power station when it is chosen as a switch.
  void on_tap() override {
    const tessera::Point p = tessera::tap_point();
    if (p.x < 0 || p.y < 0) return;
    if (ps_toggle_ && hit(SHORE, p)) {
      toggle(ps_entity_);
      return;
    }
    if (switch_node_ >= 0 && hit(switch_node_, p)) toggle(switch_entity_);
  }

  // A tap on this circle (and a little around it, for a finger), or on its row of the list.
  bool hit(int i, const tessera::Point &p) const {
    if (flow_) {
      if (!circles_[i]) return false;
      const float dx = p.x - cx_[i], dy = p.y - cy_[i];
      const float reach = d_ / 2.0f + ui::mm(3);
      return dx * dx + dy * dy <= reach * reach;
    }
    if (list_line_ <= 0) return false;
    const int r = (p.y - list_top_) / list_line_;
    return p.y >= list_top_ && r < rows_ && row_kind_[r] == i;
  }

  static void toggle(const char *entity) {
    const bool boolean = !strncmp(entity, "input_boolean.", 14);
    tessera::action(boolean ? "input_boolean.toggle" : "switch.toggle", entity);
  }

 protected:
  // ---- The flow ----
  // False when the tile is too small for it (and `must` is not set): then the list takes its place.
  bool layout_flow(lv_obj_t *parent, bool must) {
    // Where the consumers go: right of the camper above and below it, then straight right in a column of their own.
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
    int col_x[4] = {0, 0, 0, 0};
    for (int k = 0; k < columns; k++) col_x[k] = pitch * k + pitch / 2;

    cx_[SOLAR] = col_x[1], cy_[SOLAR] = row_y[0];
    cx_[SHORE] = col_x[0], cy_[SHORE] = row_y[1];
    cx_[ALTERNATOR] = col_x[0], cy_[ALTERNATOR] = row_y[2];
    cx_[BATTERY] = col_x[1], cy_[BATTERY] = row_y[2];
    cx_[HOME] = col_x[2], cy_[HOME] = row_y[1];
    static const int SLOT_COL[3] = {2, 2, 3}, SLOT_ROW[3] = {0, 2, 1};
    for (int s = 0; s < slots_; s++) {
      cx_[slot_node_[s]] = col_x[SLOT_COL[s]];
      cy_[slot_node_[s]] = row_y[SLOT_ROW[s]];
      slot_of_[slot_node_[s]] = s;
    }

    // Fonts inside a circle: the value in BODY_LARGE where it fits, the icon in the tile's icon font where it fits.
    const int inner = d - 2 * ring_;
    const int inner_w = inner - 2 * gap;
    value_font_ = ui::text_width("8,88 kW", Font::BODY_LARGE) <= inner_w * 8 / 10 &&
                          ui::line_height(Font::ICON) + 3 * ui::line_height(Font::BODY_LARGE) <= inner
                      ? Font::BODY_LARGE
                      : Font::BODY;
    const int vh = ui::line_height(value_font_);
    icon_font_ = ui::line_height(Font::ICON) + vh <= inner * 8 / 10 ? Font::ICON : Font::ICON_SMALL;
    const int ih = ui::line_height(icon_font_), sh = ui::line_height(Font::ICON_SMALL);
    home_icon_ = ui::covers(ui::icon(ICON_CAMPER), icon_font_) ? ICON_CAMPER : ICON_HOME;

    // What each circle shows: two lines under its icon where they fit (the battery with its charge beside a small
    // icon), else its one value.
    const int row_h = std::max(sh, vh);
    const bool two_fit = 3 * row_h + std::min(ih, sh) <= inner * 9 / 10 &&
                         sh + ui::text_width("8,88 kW", value_font_) <= inner_w;
    for (int i = 0; i < NODES; i++) inner_[i] = Inner::SINGLE;
    if (two_fit) {
      inner_[SHORE] = Inner::WAYS;
      if (battery_v_chosen_ || battery_a_chosen_) inner_[BATTERY] = Inner::VOLT_AMP;
      else inner_[BATTERY] = Inner::WAYS;
      if (!entity_[ALTERNATOR] && (volts_in_chosen_ || volts_out_chosen_)) inner_[ALTERNATOR] = Inner::VOLTS;
    }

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
          const float dy = std::min<float>(2 * o, r - 2);
          p[n++] = {x + edge, y};
          p[n++] = {between, y};
          p[n++] = {between, mid_f + dy};
          p[n++] = {entry(dy, -1), mid_f + dy};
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
          } else {
            p[n++] = {entry(0, 1), mid_f};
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

      const bool two = inner_[i] != Inner::SINGLE;
      // The battery's charge beside a small icon, as Home Assistant's energy card puts it, over its two lines.
      const bool soc_beside = two && i == BATTERY && soc_chosen_;
      const int head = soc_beside ? row_h : ih;
      const int content = head + (two ? 2 * row_h : vh);
      int ty = y - content / 2;
      if (soc_beside) {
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
      if (two) {
        // Two lines: an arrow or a small icon before the value, except the battery's voltage and current, centred.
        const bool marks = inner_[i] != Inner::VOLT_AMP;
        const int vw = ui::text_width(inner_[i] == Inner::WAYS ? "8,88 kW" : "88,88 V", value_font_);
        const int left = x - ((marks ? sh : 0) + vw) / 2;
        for (int k = 0; k < 2; k++) {
          if (marks) {
            row_mark_[i][k] = ui::label(parent, Font::ICON_SMALL, theme::INK);
            lv_obj_set_size(row_mark_[i][k], sh, sh);
            lv_obj_set_pos(row_mark_[i][k], left, ty + (row_h - sh) / 2);
            row_text_[i][k] = ui::label(parent, value_font_, theme::INK);
            lv_obj_set_width(row_text_[i][k], vw);
            lv_obj_set_pos(row_text_[i][k], left + sh, ty + (row_h - vh) / 2);
          } else {
            row_text_[i][k] = centred(parent, value_font_, x - r + ring_, ty + (row_h - vh) / 2, d - 2 * ring_);
          }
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

    // The two values of one's own in the free corner over the shore: the name over the value.
    const int corner_h = row_y[1] - r - gap;  // down to the shore's circle
    const int corner_w = pitch - 2 * gap;     // the shore's column, clear of the solar's name
    const int pair = nh + vh;
    int ey = 0;
    for (int i = 0; i < EXTRAS; i++) {
      if (!extra_chosen_[i] || ey + pair > corner_h || corner_w < ui::mm(10)) continue;
      extra_names_[i] = ui::label(parent, name_font, theme::MUTED);
      lv_obj_set_width(extra_names_[i], corner_w);
      lv_obj_set_pos(extra_names_[i], 0, ey);
      extra_values_[i] = ui::label(parent, value_font_, theme::INK);
      lv_obj_set_width(extra_values_[i], corner_w);
      lv_obj_set_pos(extra_values_[i], 0, ey + nh);
      ey += pair + gap;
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
    list_top_ = top;
    list_line_ = lh;
    const int name_w = width_ * 40 / 100;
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
    if (i == SHORE) {
      // Shore power and a power station in its place: together what comes in from the left.
      if (!has_[SHORE] && !has_ps_) return false;
      out = (has_[SHORE] ? (invert_shore_ ? -watts_[SHORE] : watts_[SHORE]) : 0.0f) +
            (has_ps_ ? std::max(0.0f, ps_w_) : 0.0f);
      return true;
    }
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
      for (int d = DEV1; d <= DEV2; d++)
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

  // The circle on the left is the power station while it delivers, or when no shore power is chosen.
  bool powerstation_shown() const {
    if (ps_switch_) return ps_on_;
    return ps_chosen_ && (!entity_[SHORE] || (has_ps_ && ps_w_ > DEADBAND));
  }

  // A DC-DC charger known by its voltages alone: charging while the engine runs.
  bool engine_charging() const { return !entity_[ALTERNATOR] && has_vin_ && volts_in_ >= ENGINE_ON_VOLTS; }

  // Along its line: +1 the way the line is drawn (into the camper from a source, out to a consumer), -1 the other
  // way (the battery charging, power back to the shore), 0 quiet.
  int direction(int i) const {
    if (i == ALTERNATOR && !entity_[ALTERNATOR]) return engine_charging() ? 1 : 0;
    float v;
    if (i == HOME || !value(i, v)) return 0;
    return v > DEADBAND ? 1 : v < -DEADBAND ? -1 : 0;
  }

  // "345 W", "1,23 kW", "12,5 kW", in the screen's own decimal sign.
  std::string power(float w) const {
    const float a = std::fabs(w);
    char text[24];
    if (a < 1000.0f) snprintf(text, sizeof(text), "%.0f W", a);
    else if (a < 10000.0f) snprintf(text, sizeof(text), "%.2f kW", a / 1000.0f);
    else snprintf(text, sizeof(text), "%.1f kW", a / 1000.0f);
    return decimals(text);
  }

  // "13,38 V"; "+4,2 A" and "-1,8 A", with the sign the sensor gives.
  std::string volts(float v) const {
    char text[24];
    snprintf(text, sizeof(text), "%.2f V", v);
    return decimals(text);
  }
  std::string amps(float a) const {
    char text[24];
    snprintf(text, sizeof(text), "%+.1f A", a);
    return decimals(text);
  }

  std::string decimals(char *text) const {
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
      const bool fine = !whole && std::fabs(v) < 100.0f && unit[0] == 'V' && unit[1] == '\0';  // a voltage: 13,38 V
      snprintf(out, room, whole ? "%.0f%s%s" : fine ? "%.2f%s%s" : "%.1f%s%s", v, *unit ? " " : "", unit);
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
      case SHORE: return powerstation_shown() ? ICON_POWERSTATION : ICON_SHORE;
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
      case SHORE: return plugin_->text(powerstation_shown() ? "powerstation" : "shore");
      case ALTERNATOR: return source_word();
      case BATTERY: return plugin_->text("battery");
      case HOME: return plugin_->text("home");
      case REST: return plugin_->text("rest");
      default: return name_[i][0] ? name_[i] : "–";
    }
  }

  // The name under a circle, with what does not fit inside it: the battery's charge, the charger's switch.
  std::string full_name(int i) const {
    std::string name = node_name(i);
    if (i == BATTERY && soc_chosen_ && !soc_inner_) name += " · " + (has_soc_ ? soc_text() : std::string("–"));
    if (i == switch_node_ && switch_known_) name += std::string(" · ") + plugin_->text(switch_on_ ? "on" : "off");
    if (i == SHORE && ps_switch_ && ps_on_) name += std::string(" · ") + plugin_->text("on");
    return name;
  }

  // The one value a circle shows when its two lines do not fit, and a row of the list.
  std::string single(int i) const {
    float v;
    if (i == ALTERNATOR && !entity_[ALTERNATOR]) {
      if (has_vin_ && has_vout_) return volts(volts_in_) + " / " + volts(volts_out_);
      if (has_vin_) return volts(volts_in_);
      return has_vout_ ? volts(volts_out_) : "–";
    }
    return value(i, v) ? power(v) : "–";
  }

  // The words of a value for the list: "lädt 180 W · 78 %", "Bezug 230 W", "13,38 V +4,2 A".
  std::string row_value(int i) const {
    const int dir = direction(i);
    std::string text = single(i);
    if (i == BATTERY) {
      const char *word = dir > 0 ? plugin_->text("discharging") : dir < 0 ? plugin_->text("charging") : plugin_->text("idle");
      float v;
      text = value(i, v) ? std::string(word) + " " + text : std::string();
      if (has_bv_) text += (text.empty() ? "" : " · ") + volts(battery_v_);
      if (has_soc_) text += (text.empty() ? "" : " · ") + soc_text();
      if (text.empty()) text = "–";
    } else if (i == SHORE && dir != 0) {
      text = std::string(plugin_->text(dir > 0 ? "import" : "export")) + " " + text;
    }
    if (i == switch_node_ && switch_known_) text += std::string(" · ") + plugin_->text(switch_on_ ? "on" : "off");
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
      if (values_[i]) ui::set_text(values_[i], single(i));
      if (names_[i]) ui::set_text(names_[i], full_name(i));
      show_rows(i);
    }
    if (soc_inner_) ui::set_text(soc_inner_, has_soc_ ? soc_text() : "–");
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

  // The two lines inside a circle.
  void show_rows(int i) {
    if (!row_text_[i][0]) return;
    switch (inner_[i]) {
      case Inner::WAYS: {
        // The shore: what comes in (left arrow), what goes back (right arrow). The battery: charging (down arrow)
        // first, as Home Assistant's card lists it, then discharging (up arrow). The one that does not flow is 0 W.
        float v;
        const bool known = value(i, v);
        const float into_camper = known ? std::max(0.0f, v) : 0, into_it = known ? std::max(0.0f, -v) : 0;
        const bool battery = i == BATTERY;
        ui::set_text(row_mark_[i][0], ui::icon(battery ? ICON_ARROW_DOWN : ICON_ARROW_LEFT));
        ui::set_text(row_text_[i][0], known ? power(battery ? into_it : into_camper) : "–");
        ui::set_text(row_mark_[i][1], ui::icon(battery ? ICON_ARROW_UP : ICON_ARROW_RIGHT));
        ui::set_text(row_text_[i][1], known ? power(battery ? into_camper : into_it) : "–");
        break;
      }
      case Inner::VOLT_AMP:
        ui::set_text(row_text_[i][0], has_bv_ ? volts(battery_v_) : "–");
        ui::set_text(row_text_[i][1], has_ba_ ? amps(battery_a_) : "–");
        break;
      case Inner::VOLTS:
        // The starter battery (the input), then what goes to the leisure battery (the output).
        ui::set_text(row_mark_[i][0], ui::icon(ICON_CAR_BATTERY));
        ui::set_text(row_text_[i][0], has_vin_ ? volts(volts_in_) : "–");
        ui::set_text(row_mark_[i][1], ui::icon(ICON_BATTERY_CHARGING));
        ui::set_text(row_text_[i][1], has_vout_ ? volts(volts_out_) : "–");
        break;
      default:
        break;
    }
  }

  // A circle's own colour, and its line's while power flows: Home Assistant's energy colours.
  lv_color_t node_color(int i, int dir) const {
    switch (i) {
      case SOLAR: return ui::color(theme::ENERGY_SOLAR);
      case SHORE:
        if (powerstation_shown()) return ui::color(theme::CHART_4);
        return ui::color(dir < 0 ? theme::ENERGY_RETURN : theme::ENERGY_GRID);
      case ALTERNATOR: return ui::color(theme::CHART_3);
      case BATTERY: return ui::color(dir < 0 ? theme::ENERGY_BATTERY_IN : theme::ENERGY_BATTERY_OUT);
      case HOME: return ui::color(theme::INK);
      case DEV1: return ui::color(theme::ENERGY_DEVICE_1);
      case DEV2: return ui::color(theme::ENERGY_DEVICE_2);
      default: return ui::color(theme::ENERGY_REST);
    }
  }

  // Colours by role, again after a change of the look. A quiet line is a soft track; a flowing one has its colour.
  // The charger's circle is green while its switch is on and grey while it is off.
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
      lv_color_t own = node_color(i, i == BATTERY || i == SHORE ? 1 : 0);
      if (i == switch_node_ && switch_known_)
        own = switch_on_ ? ui::tone_color(Tone::GOOD, theme::INK) : ui::color(theme::MUTED);
      lv_obj_set_style_border_color(circles_[i], own, 0);
      lv_obj_set_style_bg_color(circles_[i], lv_color_mix(own, ground, 28), 0);
      lv_obj_set_style_text_color(icons_[i], own, 0);
      float v;
      if (values_[i]) ui::set_color(values_[i], value(i, v) || (i == ALTERNATOR && (has_vin_ || has_vout_)) ? theme::INK : theme::MUTED);
      if (names_[i]) ui::set_color(names_[i], theme::MUTED);
      for (int k = 0; k < 2; k++) {
        if (row_text_[i][k]) ui::set_color(row_text_[i][k], theme::INK);
        if (!row_mark_[i][k]) continue;
        // An arrow toward the battery or the shore in its colour of that way; the charger's marks in its own.
        const bool toward_it = i == BATTERY ? k == 0 : k == 1;
        const lv_color_t mark = i == ALTERNATOR ? node_color(i, 0) : node_color(i, toward_it ? -1 : 1);
        lv_obj_set_style_text_color(row_mark_[i][k], mark, 0);
      }
    }
    if (soc_inner_) ui::set_color(soc_inner_, theme::INK);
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
  bool entity_[NODES]{};  // the node's own sensor is chosen (its power)
  bool chosen_[NODES]{};  // the node is drawn
  bool soc_chosen_ = false, battery_v_chosen_ = false, battery_a_chosen_ = false;
  bool volts_in_chosen_ = false, volts_out_chosen_ = false, ps_chosen_ = false, extra_chosen_[EXTRAS]{};
  bool invert_shore_ = false, discharge_positive_ = false;
  char source_kind_[16] = "alternator";
  uint32_t device_icon_[DEVICES]{};
  char switch_entity_[64] = "";
  int switch_node_ = -1;  // the circle a tap toggles the charger's switch on, -1 for none
  char decimal_ = '.';
  // The values.
  bool has_[NODES]{}, has_soc_ = false, has_bv_ = false, has_ba_ = false, has_vin_ = false, has_vout_ = false;
  bool has_ps_ = false, ps_switch_ = false, ps_on_ = false, ps_toggle_ = false;
  char ps_entity_[64] = "";
  float ps_w_ = 0;  // what the power station delivers, in W
  float watts_[NODES]{}, soc_ = 0, battery_v_ = 0, battery_a_ = 0, volts_in_ = 0, volts_out_ = 0;
  bool switch_on_ = false, switch_known_ = false;
  char name_[NODES][40]{};
  char extra_name_[EXTRAS][40]{}, extra_value_[EXTRAS][32]{};
  // The layout.
  int width_ = 0, height_ = 0, d_ = 0, ring_ = 2;
  bool flow_ = true;
  Font value_font_ = Font::BODY, icon_font_ = Font::ICON, list_font_ = Font::BODY;
  uint32_t home_icon_ = ICON_HOME;  // the camper when the screen has its icon, else the house
  Inner inner_[NODES]{};
  int cx_[NODES]{}, cy_[NODES]{};
  int slots_ = 0, slot_node_[3]{}, slot_of_[NODES]{};
  Path paths_[NODES];
  lv_obj_t *lines_[NODES]{}, *arrows_[NODES]{};
  lv_obj_t *circles_[NODES]{}, *icons_[NODES]{}, *values_[NODES]{}, *names_[NODES]{};
  lv_obj_t *soc_inner_{};
  lv_obj_t *row_mark_[NODES][2]{}, *row_text_[NODES][2]{};
  lv_obj_t *extra_names_[EXTRAS]{}, *extra_values_[EXTRAS]{};
  int rows_ = 0, row_kind_[MAX_ROWS]{}, list_top_ = 0, list_line_ = 0;
  lv_obj_t *row_names_[MAX_ROWS]{}, *row_values_[MAX_ROWS]{};
};

void CamperEnergy::setup() {
  add_tile("flow", [this]() { return new FlowTile(this); });
}

}  // namespace esphome::camper_energy
