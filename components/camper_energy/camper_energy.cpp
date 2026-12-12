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

// The places of the flow: the sources around the consumers in the middle. Solar above, shore power left, the alternator
// right, the battery below; HOME is the middle.
enum Node : uint8_t { SOLAR, SHORE, ALTERNATOR, BATTERY, HOME, NODES };
static constexpr int SIDES = 4;  // the nodes with a line to the middle
static const char *const ENTITY_KEY[NODES] = {"solar", "shore", "alternator", "battery", "home"};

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
static constexpr uint32_t ICON_CHEVRON = 0xF0142;      // chevron-right: the arrow on a line, turned its way
static constexpr uint32_t ICON_BATTERY_FULL = 0xF0079;
static constexpr uint32_t ICON_BATTERY_10 = 0xF007A;   // battery-10 ... battery-90 follow one by one
static constexpr uint32_t ICON_BATTERY_EMPTY = 0xF008E;
static constexpr uint32_t ICON_BATTERY_CHARGING = 0xF0084;

static constexpr float PI_F = 3.14159265f;
static constexpr int EXTRAS = 2;
static constexpr int MAX_ROWS = NODES + EXTRAS;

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

class FlowTile : public tessera::Tile {
 public:
  explicit FlowTile(CamperEnergy *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    for (int i = 0; i < NODES; i++) chosen_[i] = (c.options[ENTITY_KEY[i]] | "")[0] != '\0';
    soc_chosen_ = (c.options["soc"] | "")[0] != '\0';
    extra_chosen_[0] = (c.options["extra1"] | "")[0] != '\0';
    extra_chosen_[1] = (c.options["extra2"] | "")[0] != '\0';
    invert_shore_ = c.options["invert_shore"] | false;
    discharge_positive_ = strcmp(c.options["battery_sign"] | "charge_positive", "discharge_positive") == 0;
    copy(source_kind_, sizeof(source_kind_), c.options["alternator_kind"] | "alternator");
    deadband_ = std::max(0.0f, c.options["deadband"] | 5.0f);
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
    for (int i = 0; i < NODES; i++)
      has_[i] = chosen_[i] && watts_of(entities[ENTITY_KEY[i]], watts_[i]);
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
  // ---- The flow: five circles in a cross, a line with an arrow from each source to the middle. ----
  // False when the tile is too small for it (and `must` is not set): then the list takes its place.
  bool layout_flow(lv_obj_t *parent, bool must) {
    const int gap = ui::px(4);
    const int least_line = ui::mm(4);
    value_font_ = std::min(width_, height_) >= ui::mm(60) ? Font::TITLE : Font::BODY;
    const int lh = ui::line_height(value_font_);
    const int value_w = ui::text_width("8888 W", value_font_) + gap;
    // Up and down: solar with its value, the middle with its value, the battery with its value and its charge, and
    // two lines between them. Across: shore power, the middle, the alternator, each as wide as its value.
    int d_tall = (height_ - 4 * lh - 3 * gap - 2 * least_line) / 3;
    int d_wide = (width_ - 2 * least_line) / 3;
    int d = std::min(std::min(d_tall, d_wide), ui::mm(24));
    const int column = std::max(d, value_w);
    if (3 * column + 2 * least_line > width_) d = 0;
    if (d < ui::mm(8) && !must) return false;
    d = std::max(d, ui::px(16));
    d_ = d;
    const int col = std::max(d, value_w);

    // The middle of every circle.
    const int top_block = d + gap + lh;            // solar: circle and value
    const int bottom_block = d + gap + 2 * lh;     // battery: circle, value, charge
    const int mid_block = d + gap + lh;
    const int free_v = std::max(0, height_ - top_block - bottom_block - mid_block);
    const int line_v = free_v / 2;
    cy_[SOLAR] = d / 2;
    cy_[HOME] = top_block + line_v + d / 2;
    cy_[BATTERY] = top_block + line_v + mid_block + line_v + d / 2;
    cx_[SOLAR] = cx_[HOME] = cx_[BATTERY] = width_ / 2;
    cx_[SHORE] = col / 2;
    cx_[ALTERNATOR] = width_ - col / 2;
    cy_[SHORE] = cy_[ALTERNATOR] = cy_[HOME];

    // The icon inside a circle: the tile's icon font when it fits, else the small one.
    const Font icon_font = ui::line_height(Font::ICON) <= d * 7 / 10 ? Font::ICON : Font::ICON_SMALL;
    home_icon_ = ui::covers(ui::icon(ICON_CAMPER), icon_font) ? ICON_CAMPER : ICON_HOME;
    const int ring = std::max(2, ui::px(3));
    const int arrow = ui::line_height(Font::ICON_SMALL);

    // The lines first, so the circles lie over their ends.
    for (int i = 0; i < SIDES; i++) {
      if (!chosen_[i]) continue;
      const float dx = cx_[HOME] - cx_[i], dy = cy_[HOME] - cy_[i];
      const float length = std::sqrt(dx * dx + dy * dy);
      if (length < 1) continue;
      const float ux = dx / length, uy = dy / length;
      const float from = d / 2.0f + gap, to = length - d / 2.0f - gap;
      points_[i][0] = {static_cast<lv_value_precise_t>(cx_[i] + ux * from), static_cast<lv_value_precise_t>(cy_[i] + uy * from)};
      points_[i][1] = {static_cast<lv_value_precise_t>(cx_[i] + ux * to), static_cast<lv_value_precise_t>(cy_[i] + uy * to)};
      lines_[i] = lv_line_create(parent);
      lv_obj_remove_flag(lines_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_line_set_points(lines_[i], points_[i], 2);
      lv_obj_set_pos(lines_[i], 0, 0);
      lv_obj_set_style_line_width(lines_[i], ring, 0);
      lv_obj_set_style_line_rounded(lines_[i], true, 0);
      // The arrow in the middle of the line, pointing to the middle (it turns round when the power flows outward).
      if (to - from >= arrow + least_line / 2) {
        arrows_[i] = ui::label(parent, Font::ICON_SMALL, theme::INK);
        ui::set_text(arrows_[i], ui::icon(ICON_CHEVRON));
        lv_obj_set_size(arrows_[i], arrow, arrow);
        lv_obj_set_style_text_align(arrows_[i], LV_TEXT_ALIGN_CENTER, 0);
        const float mid = (from + to) / 2;
        lv_obj_set_pos(arrows_[i], static_cast<int>(cx_[i] + ux * mid) - arrow / 2,
                       static_cast<int>(cy_[i] + uy * mid) - arrow / 2);
        inward_angle_[i] = std::atan2(dy, dx) * 180.0f / PI_F;
      }
    }

    // The circles, their icons and values. The middle always: it holds what the camper uses.
    for (int i = 0; i < NODES; i++) {
      if (i != HOME && !chosen_[i]) continue;
      circles_[i] = part(parent);
      lv_obj_set_size(circles_[i], d, d);
      lv_obj_set_pos(circles_[i], cx_[i] - d / 2, cy_[i] - d / 2);
      lv_obj_set_style_radius(circles_[i], LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_border_width(circles_[i], ring, 0);
      lv_obj_set_style_bg_opa(circles_[i], LV_OPA_COVER, 0);
      icons_[i] = ui::label(parent, icon_font, theme::INK);
      const int ih = ui::line_height(icon_font);
      lv_obj_set_size(icons_[i], d, ih);
      lv_obj_set_pos(icons_[i], cx_[i] - d / 2, cy_[i] - ih / 2);
      lv_obj_set_style_text_align(icons_[i], LV_TEXT_ALIGN_CENTER, 0);
      values_[i] = ui::label(parent, value_font_, theme::INK);
      const int vw = i == SHORE || i == ALTERNATOR ? col : std::max(col, width_ / 3);
      lv_obj_set_width(values_[i], vw);
      lv_obj_set_pos(values_[i], cx_[i] - vw / 2, cy_[i] + d / 2 + gap);
      lv_obj_set_style_text_align(values_[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    if (chosen_[BATTERY] && soc_chosen_) {
      const int vw = std::max(col, width_ / 3);
      soc_label_ = ui::label(parent, Font::BODY, theme::MUTED);
      lv_obj_set_width(soc_label_, vw);
      lv_obj_set_pos(soc_label_, cx_[BATTERY] - vw / 2, cy_[BATTERY] + d / 2 + gap + lh);
      lv_obj_set_style_text_align(soc_label_, LV_TEXT_ALIGN_CENTER, 0);
    }

    // The two values of one's own in the upper corners, beside solar: the name over the value.
    const int corner_w = (width_ - std::max(col, width_ / 3)) / 2 - gap;
    const int name_h = ui::line_height(Font::BODY);
    if (corner_w >= ui::mm(12) && height_ >= 2 * name_h) {
      for (int i = 0; i < EXTRAS; i++) {
        if (!extra_chosen_[i]) continue;
        const int x = i == 0 ? 0 : width_ - corner_w;
        const lv_text_align_t align = i == 0 ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT;
        extra_names_[i] = ui::label(parent, Font::BODY, theme::MUTED);
        lv_obj_set_width(extra_names_[i], corner_w);
        lv_obj_set_pos(extra_names_[i], x, 0);
        lv_obj_set_style_text_align(extra_names_[i], align, 0);
        extra_values_[i] = ui::label(parent, value_font_, theme::INK);
        lv_obj_set_width(extra_values_[i], corner_w);
        lv_obj_set_pos(extra_values_[i], x, name_h);
        lv_obj_set_style_text_align(extra_values_[i], align, 0);
      }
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

  // ---- What the values mean. ----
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
    for (int i = 0; i < SIDES; i++) {
      float in;
      if (inflow(i, in)) {
        sum += in;
        any = true;
      }
    }
    out = std::max(0.0f, sum);
    return any;
  }

  // -1 out of the camper, 0 quiet, +1 into it.
  int direction(int i) const {
    float in;
    if (!inflow(i, in)) return 0;
    return in > deadband_ ? 1 : in < -deadband_ ? -1 : 0;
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

  std::string soc_text() const {
    char text[12];
    snprintf(text, sizeof(text), "%.0f %%", std::min(100.0f, std::max(0.0f, soc_)));
    return text;
  }

  // The words of a source's state for the list: "lädt 180 W", "Bezug 230 W".
  std::string row_value(int i) const {
    float in;
    if (i == HOME) {
      float use;
      return consumption(use) ? power(use) : "–";
    }
    if (!inflow(i, in)) return "–";
    const int dir = direction(i);
    std::string text = power(in);
    if (i == BATTERY) {
      const char *word = dir > 0 ? plugin_->text("discharging") : dir < 0 ? plugin_->text("charging") : plugin_->text("idle");
      text = std::string(word) + " " + text;
      if (has_soc_) text += " · " + soc_text();
    } else if (i == SHORE && dir != 0) {
      text = std::string(plugin_->text(dir > 0 ? "import" : "export")) + " " + text;
    }
    return text;
  }

  const char *node_name(int i) const {
    switch (i) {
      case SOLAR: return plugin_->text("solar");
      case SHORE: return plugin_->text("shore");
      case ALTERNATOR: return source_word();
      case BATTERY: return plugin_->text("battery");
      default: return plugin_->text("home");
    }
  }

  // Every text and icon, then the colours.
  void show() {
    if (flow_) {
      const uint32_t FIXED_ICONS[NODES] = {ICON_SOLAR, ICON_SHORE, 0, 0, home_icon_};
      for (int i = 0; i < NODES; i++) {
        if (!circles_[i]) continue;
        const uint32_t glyph = i == ALTERNATOR ? source_icon() : i == BATTERY ? battery_icon() : FIXED_ICONS[i];
        ui::set_text(icons_[i], ui::icon(glyph));
        float w;
        if (i == HOME) ui::set_text(values_[i], consumption(w) ? power(w) : "–");
        else ui::set_text(values_[i], inflow(i, w) ? power(w) : "–");
      }
      if (soc_label_) ui::set_text(soc_label_, has_soc_ ? soc_text() : "–");
      for (int i = 0; i < SIDES; i++) {
        if (!arrows_[i]) continue;
        const int dir = direction(i);
        shown(arrows_[i], dir != 0);
        if (dir != 0) ui::rotate(arrows_[i], dir > 0 ? inward_angle_[i] : inward_angle_[i] + 180.0f);
      }
      for (int i = 0; i < EXTRAS; i++) {
        if (!extra_names_[i]) continue;
        ui::set_text(extra_names_[i], extra_name_[i]);
        ui::set_text(extra_values_[i], extra_value_[i][0] ? extra_value_[i] : "–");
      }
    } else {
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
    }
    paint();
  }

  // The colour of a source's line and arrow as the power flows now: Home Assistant's energy colours.
  lv_color_t flow_color(int i, int dir) const {
    switch (i) {
      case SOLAR: return ui::color(theme::ENERGY_SOLAR);
      case SHORE: return ui::color(dir < 0 ? theme::ENERGY_RETURN : theme::ENERGY_GRID);
      case ALTERNATOR: return ui::color(theme::ENERGY_DEVICE_1);
      case BATTERY: return ui::color(dir < 0 ? theme::ENERGY_BATTERY_IN : theme::ENERGY_BATTERY_OUT);
      default: return ui::color(theme::INK);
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
      const int dir = i < SIDES ? direction(i) : 0;
      const lv_color_t own = i == BATTERY ? ui::color(theme::ENERGY_BATTERY_OUT) : flow_color(i, dir);
      lv_obj_set_style_border_color(circles_[i], own, 0);
      lv_obj_set_style_bg_color(circles_[i], lv_color_mix(own, ground, 40), 0);
      lv_obj_set_style_text_color(icons_[i], own, 0);
      const bool known = i == HOME ? true : has_[i];
      ui::set_color(values_[i], known ? theme::INK : theme::MUTED);
    }
    for (int i = 0; i < SIDES; i++) {
      const int dir = direction(i);
      const lv_color_t c = dir != 0 ? flow_color(i, dir) : ui::color(theme::TRACK);
      if (lines_[i]) lv_obj_set_style_line_color(lines_[i], c, 0);
      if (arrows_[i]) lv_obj_set_style_text_color(arrows_[i], c, 0);
    }
    if (soc_label_) ui::set_color(soc_label_, theme::MUTED);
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
  float deadband_ = 5.0f;
  char decimal_ = '.';
  // The values.
  bool has_[NODES]{}, has_soc_ = false;
  float watts_[NODES]{}, soc_ = 0;
  char extra_name_[EXTRAS][40]{}, extra_value_[EXTRAS][32]{};
  // The layout.
  int width_ = 0, height_ = 0, d_ = 0;
  uint32_t home_icon_ = ICON_HOME;  // the camper when the screen has its icon, else the house
  bool flow_ = true;
  Font value_font_ = Font::BODY, list_font_ = Font::BODY;
  int cx_[NODES]{}, cy_[NODES]{};
  float inward_angle_[SIDES]{};
  lv_point_precise_t points_[SIDES][2]{};
  lv_obj_t *lines_[SIDES]{}, *arrows_[SIDES]{};
  lv_obj_t *circles_[NODES]{}, *icons_[NODES]{}, *values_[NODES]{}, *soc_label_{};
  lv_obj_t *extra_names_[EXTRAS]{}, *extra_values_[EXTRAS]{};
  int rows_ = 0, row_kind_[MAX_ROWS]{};
  lv_obj_t *row_names_[MAX_ROWS]{}, *row_values_[MAX_ROWS]{};
};

void CamperEnergy::setup() {
  add_tile("flow", [this]() { return new FlowTile(this); });
}

}  // namespace esphome::camper_energy
