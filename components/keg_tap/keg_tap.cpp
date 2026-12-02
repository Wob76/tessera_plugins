#include "keg_tap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "esphome/core/log.h"

namespace esphome::keg_tap {

static const char *const TAG = "keg_tap";
using tessera::Font;
namespace ui = tessera::ui;

constexpr uint32_t FRIDGE_ICON = 0xF0290;
constexpr uint32_t CHECK_ICON = 0xF012C;
constexpr size_t MAX_FILL_SEGMENTS = 24;
constexpr size_t MAX_BUBBLES = 6;
constexpr float TWO_PI = 6.2831853071795864769f;

class KegTile : public tessera::Tile {
 public:
  KegTile(KegTap *plugin, bool keg2)
      : plugin_(plugin),
        keg2_(keg2),
        volume_(plugin->volume(keg2)),
        label_(plugin->label(keg2)),
        capacity_(plugin->capacity(keg2)),
        glasses_(plugin->glasses(keg2)),
        flow_(plugin->flow(keg2)) {}

  void create(const tessera::TileContext &context) override {
    width_ = context.width;
    height_ = context.height;
    wide_ = context.columns > 1;
    tall_ = context.rows > 1;
    tile_ = context.tile;
    const char *action_entity =
        context.options["action_entity"] |
        (keg2_ ? "select.keg_scales_keg_2_control_action" : "select.keg_scales_keg_1_control_action");
    action_entity_ = action_entity;
    const char *history_entity =
        context.options["history_entity"] |
        (keg2_ ? "sensor.keg_scales_keg_2_remaining_volume" : "sensor.keg_scales_keg_1_remaining_volume");
    history_entity_ = history_entity;

    surface_ = lv_obj_get_parent(context.parent);

    const int segment_count =
        std::clamp(width_ / std::max(1, ui::px(4)), 12, static_cast<int>(MAX_FILL_SEGMENTS));
    fill_count_ = static_cast<size_t>(segment_count);

    // Rounded clipping container for the beer fill. Everything inside it (amber body,
    // foam, bubbles) is clipped to the rounded corners, so the strips can stay square.
    // Created before the labels so the text stays on top.
    fill_clip_ = lv_obj_create(context.parent);
    lv_obj_remove_flag(fill_clip_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(fill_clip_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(fill_clip_, width_, height_);
    lv_obj_set_pos(fill_clip_, 0, 0);
    lv_obj_set_style_bg_opa(fill_clip_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(fill_clip_, 0, 0);
    lv_obj_set_style_pad_all(fill_clip_, 0, 0);
    lv_obj_set_style_radius(fill_clip_, ui::px(12), 0);  // match the card's corner radius
    lv_obj_set_style_clip_corner(fill_clip_, true, 0);

    // Create amber body segments (flat bottom, wavy top)
    for (size_t i = 0; i < fill_count_; ++i) {
      fill_segments_[i] = lv_obj_create(fill_clip_);
      lv_obj_remove_flag(fill_segments_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_obj_remove_flag(fill_segments_[i], LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_set_style_bg_color(fill_segments_[i], theme::color(theme::AMBER_TRACK), 0);
      lv_obj_set_style_bg_opa(fill_segments_[i], LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(fill_segments_[i], 0, 0);
      lv_obj_set_style_radius(fill_segments_[i], 0, 0);
      lv_obj_add_flag(fill_segments_[i], LV_OBJ_FLAG_HIDDEN);
    }

    // Create white foam head segments that sit right along the wave peaks
    for (size_t i = 0; i < fill_count_; ++i) {
      foam_segments_[i] = lv_obj_create(fill_clip_);
      lv_obj_remove_flag(foam_segments_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_obj_remove_flag(foam_segments_[i], LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_set_style_bg_color(foam_segments_[i], lv_color_white(), 0);
      lv_obj_set_style_bg_opa(foam_segments_[i], LV_OPA_30, 0);
      lv_obj_set_style_border_width(foam_segments_[i], 0, 0);
      lv_obj_set_style_radius(foam_segments_[i], ui::px(2), 0);
      lv_obj_add_flag(foam_segments_[i], LV_OBJ_FLAG_HIDDEN);
    }

    // Create subtle carbonation bubbles inside the beer
    for (size_t i = 0; i < MAX_BUBBLES; ++i) {
      bubbles_[i] = lv_obj_create(fill_clip_);
      lv_obj_remove_flag(bubbles_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_obj_remove_flag(bubbles_[i], LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_set_style_bg_color(bubbles_[i], lv_color_white(), 0);
      lv_obj_set_style_bg_opa(bubbles_[i], LV_OPA_30, 0);
      lv_obj_set_style_border_width(bubbles_[i], 0, 0);
      lv_obj_set_style_radius(bubbles_[i], LV_RADIUS_CIRCLE, 0);
      lv_obj_set_size(bubbles_[i], ui::px(3), ui::px(3));
      lv_obj_add_flag(bubbles_[i], LV_OBJ_FLAG_HIDDEN);
    }

    title_ = ui::label(context.parent, Font::BODY, theme::MUTED);
    icon_label_ = ui::label(context.parent, Font::ICON, theme::ACCENT);
    glasses_label_ = ui::label(context.parent, Font::VALUE, theme::INK);
    lv_obj_set_style_text_align(glasses_label_, LV_TEXT_ALIGN_CENTER, 0);
    unit_label_ = ui::label(context.parent, Font::BODY, theme::INK_SOFT);
    volume_label_ = ui::label(context.parent, Font::BODY, theme::MUTED);
    flow_label_ = ui::label(context.parent, Font::BODY, theme::MUTED);
    lv_obj_set_style_text_align(unit_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(flow_label_, LV_TEXT_ALIGN_CENTER, 0);
  }

  void on_tick(uint32_t) override {
    const char *fallback_title = plugin_->text(keg2_ ? "keg_2" : "keg_1");
    const std::string label = label_ == nullptr ? "" : label_->state;
    ui::set_text(title_, label.empty() ? fallback_title : label.c_str());
    lv_obj_set_style_text_align(title_, LV_TEXT_ALIGN_LEFT, 0);
    ui::set_text(icon_label_, ui::icon(FRIDGE_ICON));
    const Font icon_font = tall_ ? Font::ICON : Font::ICON_SMALL;
    ui::set_font(icon_label_, icon_font);
    lv_obj_set_style_text_align(icon_label_, LV_TEXT_ALIGN_CENTER, 0);

    char glasses_text[16];
    const float count = glasses_ == nullptr ? NAN : glasses_->state;
    if (std::isfinite(count)) {
      const int whole_count = std::max(0, static_cast<int>(std::lround(count)));
      std::snprintf(glasses_text, sizeof(glasses_text), "%d", whole_count);
      ui::set_text(unit_label_, plugin_->text(whole_count == 1 ? "glass" : "glasses"));
    } else {
      std::snprintf(glasses_text, sizeof(glasses_text), "--");
      ui::set_text(unit_label_, plugin_->text("glasses"));
    }
    ui::set_text(glasses_label_, glasses_text);
    empty_ = std::isfinite(count) && std::lround(count) <= 0;

    char volume_text[24];
    const float volume = volume_ == nullptr ? NAN : volume_->state;
    if (std::isfinite(volume)) {
      if (volume >= 0.0f && volume < 1.0f) {
        std::snprintf(volume_text, sizeof(volume_text), "%.0f mL", volume * 1000.0f);
      } else {
        std::snprintf(volume_text, sizeof(volume_text), "%.1f L", volume);
      }
    } else {
      std::snprintf(volume_text, sizeof(volume_text), "-- L");
    }
    ui::set_text(volume_label_, volume_text);
    update_volume_fill(volume);

    pouring_ = (flow_ != nullptr && flow_->state);
    low_stock_ = std::isfinite(count) && std::lround(count) <= 5;
    char pouring_text[48];
    const char *status_text;
    if (empty_) {
      status_text = plugin_->text("empty");
    } else if (pouring_) {
      status_text = plugin_->text("pouring");
    } else {
      status_text = plugin_->text("ready");
    }
    ui::set_text(flow_label_, status_text);

    const Font count_font = !tall_ && !wide_ ? Font::HEADLINE : Font::VALUE;
    ui::set_font(glasses_label_, count_font);
    const int title_height = ui::line_height(Font::BODY);
    const int count_height = ui::line_height(count_font);
    const int row_height = ui::line_height(Font::BODY);
    const int pad = ui::px(wide_ ? 12 : 8);
    const int gap = ui::px(4);
    const int icon_slot_size = ui::px(wide_ && tall_ ? 44 : tall_ ? 36 : 28);
    const int icon_font_size = ui::text_width(ui::icon(FRIDGE_ICON), icon_font);
    const int icon_font_height = ui::line_height(icon_font);
    const int icon_x = pad;
    const int icon_y = pad;
    const int title_x = icon_x + icon_slot_size + gap;
    const int header_height = std::max(icon_slot_size, title_height);
    // 1x2 (narrow + tall): status text moves to a centered footer so the title gets the full header width
    const bool narrow_tall_layout = !wide_ && tall_;
    const int footer_height = narrow_tall_layout && !empty_ ? row_height + gap : 0;
    const int content_top = pad + header_height + gap;
    const int content_bottom = height_ - pad - footer_height;
    const int content_height = std::max(0, content_bottom - content_top);
    set_hidden(glasses_label_, empty_);
    set_hidden(unit_label_, empty_);
    set_hidden(volume_label_, false);

    lv_obj_set_size(icon_label_, icon_font_size, icon_font_height);
    lv_obj_set_pos(icon_label_, icon_x + (icon_slot_size - icon_font_size) / 2,
                    icon_y + (header_height - icon_font_height) / 2);
    const int status_width = ui::text_width(status_text, Font::BODY);
    const int status_x = std::max(title_x + gap, width_ - pad - status_width);
    const int title_width = narrow_tall_layout ? std::max(0, width_ - pad - title_x)
                                               : std::max(0, status_x - title_x - gap);
    lv_obj_set_pos(title_, title_x, icon_y + (header_height - title_height) / 2);
    lv_obj_set_size(title_, title_width, title_height);

    if (empty_) {
      ui::set_font(flow_label_, Font::HEADLINE);
      lv_obj_set_style_text_align(flow_label_, LV_TEXT_ALIGN_CENTER, 0);
      ui::set_font(volume_label_, Font::BODY);
      const int status_height = ui::line_height(Font::HEADLINE);
      const int volume_height = ui::line_height(Font::BODY);
      const int empty_gap = ui::px(4);
      const int stack_height = status_height + empty_gap + volume_height;
      const int stack_y = content_top + std::max(0, (content_height - stack_height) / 2);
      const int content_width = width_ - pad * 2;
      lv_obj_set_size(flow_label_, content_width, status_height);
      lv_obj_set_pos(flow_label_, pad, stack_y);
      lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_size(volume_label_, content_width, volume_height);
      lv_obj_set_pos(volume_label_, pad, stack_y + status_height + empty_gap);
    } else {
      ui::set_font(flow_label_, Font::BODY);
      if (narrow_tall_layout) {
        // Centered along the bottom of the card
        lv_obj_set_style_text_align(flow_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(flow_label_, width_ - pad * 2, row_height);
        lv_obj_set_pos(flow_label_, pad, height_ - pad - row_height);
      } else {
        lv_obj_set_style_text_align(flow_label_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(flow_label_, width_ - status_x - pad, row_height);
        lv_obj_set_pos(flow_label_, status_x, icon_y + (header_height - row_height) / 2);
      }

      const int content_width = width_ - pad * 2;
      const bool stacked_layout = wide_ && tall_;
      const int detail_gap = ui::px(8);
      const char *unit_text = plugin_->text(std::isfinite(count) && std::lround(count) == 1 ? "glass" : "glasses");
      const int volume_height = row_height;
      const int count_row_height = std::max(count_height, row_height);
      const int stack_height =
          count_row_height + gap + row_height + (stacked_layout ? gap + volume_height : 0);
      const int stack_y = content_top + std::max(0, (content_height - stack_height) / 2);
      lv_obj_set_style_text_align(glasses_label_, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_size(glasses_label_, content_width, count_height);
      if (wide_) {
        const Font wide_detail_font = Font::VALUE;
        const int wide_detail_height = ui::line_height(wide_detail_font);
        const int detail_column_gap = ui::px(12);
        const int column_width = (content_width - detail_column_gap) / 2;
        const int count_width = ui::text_width(glasses_text, count_font) + ui::px(8);
        const int unit_width = ui::text_width(unit_text, Font::BODY) + ui::px(8);
        const int group_width = count_width + detail_gap + unit_width;
        const int group_x = pad + std::max(0, (column_width - group_width) / 2);
        const int wide_row_height = std::max(count_height, wide_detail_height);
        const int row_y = content_top + std::max(0, (content_height - wide_row_height) / 2);
        const int volume_x = pad + column_width + detail_column_gap;
        const int volume_width = content_width - column_width - detail_column_gap;
        lv_obj_set_style_text_align(glasses_label_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(glasses_label_, count_width, count_height);
        lv_obj_set_pos(glasses_label_, group_x, row_y + (wide_row_height - count_height) / 2);
        ui::set_font(unit_label_, Font::BODY);
        lv_obj_set_style_text_align(unit_label_, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(unit_label_, unit_width, row_height);
        const int unit_y = row_y + (wide_row_height - row_height) / 2;
        lv_obj_set_pos(unit_label_, group_x + count_width + detail_gap, unit_y);
        ui::set_font(volume_label_, wide_detail_font);
        lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(volume_label_, volume_width, wide_detail_height);
        lv_obj_set_pos(volume_label_, volume_x, row_y + (wide_row_height - wide_detail_height) / 2);
      } else if (!tall_) {
        const int count_width = ui::text_width(glasses_text, count_font) + ui::px(10);
        const int unit_width = ui::text_width(unit_text, Font::BODY) + ui::px(10);
        const int group_width = count_width + detail_gap + unit_width;
        const int group_x = pad + std::max(0, (content_width - group_width) / 2);
        const int group_height = count_row_height + gap + volume_height;
        const int group_y = content_top + std::max(0, (content_height - group_height) / 2);
        lv_obj_set_style_text_align(glasses_label_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(glasses_label_, count_width, count_height);
        lv_obj_set_pos(glasses_label_, group_x, group_y + (count_row_height - count_height) / 2);
        lv_obj_set_style_text_align(unit_label_, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(unit_label_, unit_width, row_height);
        const int unit_y = group_y + (count_row_height - row_height) / 2;
        lv_obj_set_pos(unit_label_, group_x + count_width + detail_gap, unit_y);
        lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(volume_label_, content_width, volume_height);
        lv_obj_set_pos(volume_label_, pad, group_y + count_row_height + gap);
      } else if (narrow_tall_layout) {
        const int count_width = ui::text_width(glasses_text, count_font) + ui::px(4);
        const int unit_width = ui::text_width(unit_text, Font::BODY) + ui::px(4);
        const int group_width = count_width + detail_gap + unit_width;
        const int group_x = pad + std::max(0, (content_width - group_width) / 2);
        lv_obj_set_style_text_align(glasses_label_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(glasses_label_, count_width, count_height);
        lv_obj_set_pos(glasses_label_, group_x, stack_y + (count_row_height - count_height) / 2);
        lv_obj_set_style_text_align(unit_label_, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(unit_label_, unit_width, row_height);
        lv_obj_set_pos(unit_label_, group_x + count_width + detail_gap, stack_y + (count_row_height - row_height) / 2);
        lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(volume_label_, content_width, volume_height);
        lv_obj_set_pos(volume_label_, pad, stack_y + count_row_height + gap);
      } else {
        lv_obj_set_pos(glasses_label_, pad, stack_y);
        lv_obj_set_style_text_align(unit_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(unit_label_, content_width, row_height);
        lv_obj_set_pos(unit_label_, pad, stack_y + count_height + gap);
        lv_obj_set_style_text_align(volume_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(volume_label_, content_width, volume_height);
        lv_obj_set_pos(volume_label_, pad, stack_y + count_height + gap + row_height + gap);
      }
    }

    apply_state_colors();
  }

  void on_tap() override {
    const char *fallback_title = plugin_->text(keg2_ ? "keg_2" : "keg_1");
    const std::string label = label_ == nullptr ? "" : label_->state;
    plugin_->open_history(keg2_, history_entity_, action_entity_, tile_, label.empty() ? fallback_title : label);
  }

  void on_theme() override {
    apply_state_colors();
  }

 private:
  void update_volume_fill(float volume) {
    const float capacity = capacity_ == nullptr ? NAN : capacity_->state;
    const float fraction = !empty_ && std::isfinite(volume) && std::isfinite(capacity) && capacity > 0.0f
                            ? std::clamp(volume / capacity, 0.0f, 1.0f)
                            : 0.0f;
    const int fill_height = static_cast<int>(std::lround(height_ * fraction));
    const int fill_top = height_ - fill_height;
    const int amplitude = fraction > 0.0f && fraction < 1.0f ? std::min(ui::px(4), fill_height / 3) : 0;
    const int foam_height = ui::px(4);

    for (size_t i = 0; i < fill_count_; ++i) {
      const int x_start = static_cast<int>(i * static_cast<size_t>(width_) / fill_count_);
      const int x_end = static_cast<int>((i + 1) * static_cast<size_t>(width_) / fill_count_);
      int wave_offset = 0;
      if (amplitude > 0) {
        const float phase = static_cast<float>(i) * TWO_PI / static_cast<float>(fill_count_);
        wave_offset = static_cast<int>(std::lround(amplitude * std::sin(phase)));
      }
      const int top = std::clamp(fill_top + wave_offset, 0, std::max(0, height_ - 1));
      const int segment_height = height_ - top;

      // Amber liquid body (square strips; the clip container rounds the corners)
      set_hidden(fill_segments_[i], segment_height <= 0);
      if (segment_height > 0) {
        lv_obj_set_pos(fill_segments_[i], x_start, top);
        lv_obj_set_size(fill_segments_[i], x_end - x_start + 1, segment_height);
      }

      // White beer foam head right along the wave top
      set_hidden(foam_segments_[i], segment_height <= 0 || fraction >= 0.99f);
      if (segment_height > 0 && fraction < 0.99f) {
        lv_obj_set_pos(foam_segments_[i], x_start, std::max(0, top - foam_height));
        lv_obj_set_size(foam_segments_[i], x_end - x_start + 1, foam_height);
      }
    }

    // Position carbonation bubbles inside the liquid area
    for (size_t i = 0; i < MAX_BUBBLES; ++i) {
      bool show_bubble = !empty_ && fraction > 0.1f;
      set_hidden(bubbles_[i], !show_bubble);
      if (show_bubble) {
        int bx = width_ * (2 + (i * 3) % 7) / 10;
        int by = height_ - (fill_height * (1 + (i * 2) % 7) / 8);
        lv_obj_set_pos(bubbles_[i], bx, by);
      }
    }
  }

  static void set_hidden(lv_obj_t *obj, bool hidden) {
    const bool is_hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (hidden && !is_hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (!hidden && is_hidden) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }

  void apply_state_colors() {
    const theme::Role surface_role = !empty_ && pouring_ ? theme::ACCENT_TINT : theme::CARD;
    const theme::Role count_text = empty_ ? theme::MUTED : low_stock_ ? theme::MARK_AMBER : theme::INK;
    const theme::Role secondary_text = empty_ ? theme::SUBTLE : theme::INK_SOFT;
    const theme::Role icon_color = empty_ ? theme::MUTED : pouring_ ? theme::ON_ACCENT : theme::ACCENT;
    lv_obj_set_style_bg_opa(surface_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(surface_, theme::color(surface_role), 0);
    for (size_t i = 0; i < fill_count_; ++i) {
      lv_obj_set_style_bg_color(fill_segments_[i], theme::color(theme::AMBER_TRACK), 0);
      lv_obj_set_style_bg_color(foam_segments_[i], lv_color_white(), 0);
    }
    for (size_t i = 0; i < MAX_BUBBLES; ++i) {
      lv_obj_set_style_bg_color(bubbles_[i], lv_color_white(), 0);
    }
    lv_obj_set_style_text_color(icon_label_, theme::color(icon_color), 0);
    ui::set_color(title_, empty_ ? theme::SUBTLE : theme::MUTED);
    ui::set_color(glasses_label_, count_text);
    ui::set_color(unit_label_, secondary_text);
    ui::set_color(volume_label_, secondary_text);
    ui::set_color(flow_label_, empty_ ? theme::MARK_AMBER
                                      : pouring_ ? theme::ACCENT
                                                 : theme::MUTED);
  }

  KegTap *plugin_;
  bool keg2_;
  bool wide_ = false;
  bool tall_ = false;
  bool pouring_ = false;
  bool low_stock_ = false;
  bool empty_ = false;
  sensor::Sensor *volume_;
  text_sensor::TextSensor *label_;
  number::Number *capacity_;
  sensor::Sensor *glasses_;
  binary_sensor::BinarySensor *flow_;
  std::string action_entity_;
  std::string history_entity_;
  int tile_ = -1;
  int width_ = 0;
  int height_ = 0;
  size_t fill_count_ = 0;
  std::array<lv_obj_t *, MAX_FILL_SEGMENTS> fill_segments_{};
  std::array<lv_obj_t *, MAX_FILL_SEGMENTS> foam_segments_{};
  std::array<lv_obj_t *, MAX_BUBBLES> bubbles_{};
  lv_obj_t *surface_{};
  lv_obj_t *fill_clip_{};
  lv_obj_t *icon_label_{};
  lv_obj_t *title_{};
  lv_obj_t *volume_label_{};
  lv_obj_t *glasses_label_{};
  lv_obj_t *unit_label_{};
  lv_obj_t *flow_label_{};
};

class Co2Tile : public tessera::Tile {
 public:
  explicit Co2Tile(KegTap *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &context) override {
    width_ = context.width;
    height_ = context.height;
    wide_ = context.columns > 1;
    tall_ = context.rows > 1;
    tile_ = context.tile;
    title_ = context.name == nullptr ? "" : context.name;
    const char *configured_history_entity = context.options["history_entity"] | "sensor.keg_scales_co2_content_weight";
    const char *history_entity = context.entity != nullptr && context.entity[0] != '\0'
                                     ? context.entity
                                     : configured_history_entity;
    const char *action_entity = context.options["action_entity"] | "select.keg_scales_co2_control_action";
    history_entity_ = history_entity;
    action_entity_ = action_entity;

    surface_ = lv_obj_get_parent(context.parent);
    icon_label_ = ui::label(context.parent, Font::ICON_SMALL, theme::ACCENT);
    title_label_ = ui::label(context.parent, Font::BODY, theme::MUTED);
    value_label_ = ui::label(context.parent, Font::VALUE, theme::INK);
    lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(icon_label_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(title_label_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(value_label_, LV_OBJ_FLAG_CLICKABLE);
  }

  void on_state(JsonObjectConst data) override {
    state_ = data["state"] | "--";
    unit_ = data["attributes"]["unit_of_measurement"] | "kg";
    const char *entity_name = data["name"] | "";
    if (entity_name[0] != '\0') entity_name_ = entity_name;
  }

  void on_tick(uint32_t) override {
    const Font icon_font = tall_ ? Font::ICON : Font::ICON_SMALL;
    const Font value_font = !tall_ && !wide_ ? Font::HEADLINE : Font::VALUE;
    const int pad = ui::px(wide_ ? 12 : 8);
    const int gap = ui::px(4);
    const int icon_size = ui::px(wide_ && tall_ ? 44 : tall_ ? 36 : 28);
    const int title_height = ui::line_height(Font::BODY);
    const int title_x = pad + icon_size + gap;

    ui::set_text(icon_label_, ui::icon(FRIDGE_ICON));
    ui::set_font(icon_label_, icon_font);
    lv_obj_set_style_text_align(icon_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(icon_label_, icon_size, icon_size);
    lv_obj_set_pos(icon_label_, pad, pad);
    ui::set_text(title_label_, title_.empty() ? entity_name_.empty() ? plugin_->text("co2_bottle")
                                                                  : entity_name_.c_str()
                                              : title_.c_str());
    lv_obj_set_size(title_label_, width_ - title_x - pad, title_height);
    lv_obj_set_pos(title_label_, title_x, pad + (icon_size - title_height) / 2);

    char value[48];
    if (state_.empty() || state_ == "unknown" || state_ == "unavailable") {
      std::snprintf(value, sizeof(value), "-- %s", unit_.c_str());
    } else {
      std::snprintf(value, sizeof(value), "%s %s", state_.c_str(), unit_.c_str());
    }
    ui::set_text(value_label_, value);
    ui::set_font(value_label_, value_font);
    const int value_height = ui::line_height(value_font);
    const int content_top = pad + icon_size + gap;
    const int content_height = std::max(0, height_ - content_top - pad);
    lv_obj_set_size(value_label_, width_ - pad * 2, value_height);
    lv_obj_set_pos(value_label_, pad, content_top + std::max(0, (content_height - value_height) / 2));
    apply_theme();
  }

  void on_theme() override {
    apply_theme();
  }

  void on_tap() override {
    const std::string title = title_.empty() ? entity_name_.empty() ? plugin_->text("co2_bottle") : entity_name_
                                             : title_;
    plugin_->open_co2_history(history_entity_, action_entity_, tile_, title, state_, unit_);
  }

 private:
  void apply_theme() {
    lv_obj_set_style_bg_opa(surface_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(surface_, theme::color(theme::CARD), 0);
    ui::set_color(icon_label_, theme::ACCENT);
    ui::set_color(title_label_, theme::MUTED);
    ui::set_color(value_label_, theme::INK);
  }

  KegTap *plugin_;
  bool wide_{};
  bool tall_{};
  int width_{};
  int height_{};
  int tile_{-1};
  std::string title_;
  std::string entity_name_;
  std::string state_{"--"};
  std::string unit_{"kg"};
  std::string history_entity_;
  std::string action_entity_;
  lv_obj_t *surface_{};
  lv_obj_t *icon_label_{};
  lv_obj_t *title_label_{};
  lv_obj_t *value_label_{};
};

class KegHistoryCard : public tessera::Card {
 public:
  explicit KegHistoryCard(KegTap *plugin) : plugin_(plugin) {}

  ~KegHistoryCard() override {
    if (plugin_ != nullptr) plugin_->clear_history_card(this);
  }

  void open(const tessera::CardContext &context) override {
    entity_ = context.entity == nullptr ? "" : context.entity;
    tile_ = context.tile;
    keg2_ = plugin_->history_keg2();
    co2_ = plugin_->history_co2();
    action_entity_ = plugin_->history_action_entity();
    action_card_id_ = plugin_->history_action_card_id();
    live_value_ = plugin_->history_live_value();
    unit_ = plugin_->history_unit();
    plugin_->set_history_card(this);

    reading_ = ui::label(context.parent, Font::VALUE, theme::INK);
    action_button_ = ui::block(context.parent, theme::CARD);
    lv_obj_add_flag(action_button_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(action_button_, ui::px(10), 0);
    lv_obj_set_style_border_width(action_button_, ui::px(1), 0);
    action_label_ = ui::label(action_button_, Font::BODY, theme::ACCENT);
    lv_obj_set_style_text_align(action_label_, LV_TEXT_ALIGN_CENTER, 0);
    ui::set_text(action_label_, plugin_->text("history_actions"));
    lv_obj_remove_flag(action_label_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        action_button_,
        [](lv_event_t *event) {
          auto *card = static_cast<KegHistoryCard *>(lv_event_get_user_data(event));
          card->open_actions();
        },
        LV_EVENT_SHORT_CLICKED, this);

    graph_panel_ = ui::block(context.parent, theme::CARD);
    lv_obj_set_style_radius(graph_panel_, ui::px(16), 0);
    lv_obj_set_style_border_width(graph_panel_, 0, 0);
    for (size_t i = 0; i < grid_lines_.size(); ++i) {
      grid_lines_[i] = ui::block(graph_panel_, theme::MUTED);
      lv_obj_set_style_bg_opa(grid_lines_[i], LV_OPA_20, 0);
      lv_obj_remove_flag(grid_lines_[i], LV_OBJ_FLAG_CLICKABLE);
    }

    maximum_label_ = ui::label(graph_panel_, Font::BODY, theme::MUTED);
    minimum_label_ = ui::label(graph_panel_, Font::BODY, theme::MUTED);
    start_label_ = ui::label(graph_panel_, Font::BODY, theme::MUTED);
    end_label_ = ui::label(graph_panel_, Font::BODY, theme::MUTED);
    status_label_ = ui::label(graph_panel_, Font::BODY_LARGE, theme::MUTED);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
    line_ = lv_line_create(graph_panel_);
    lv_obj_remove_flag(line_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_color(line_, theme::color(theme::ACCENT), 0);
    lv_obj_set_style_line_width(line_, ui::px(3), 0);
    lv_obj_set_style_line_rounded(line_, true, 0);
    marker_ = ui::block(graph_panel_, theme::ACCENT);
    lv_obj_set_style_radius(marker_, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(marker_, LV_OBJ_FLAG_CLICKABLE);

    range_panel_ = ui::block(context.parent, theme::CARD);
    lv_obj_set_style_radius(range_panel_, LV_RADIUS_CIRCLE, 0);
    for (size_t i = 0; i < range_buttons_.size(); ++i) {
      range_buttons_[i] = ui::block(range_panel_, theme::CARD);
      lv_obj_add_flag(range_buttons_[i], LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_radius(range_buttons_[i], LV_RADIUS_CIRCLE, 0);
      range_labels_[i] = ui::label(range_buttons_[i], Font::BODY, theme::INK_SOFT);
      lv_obj_set_style_text_align(range_labels_[i], LV_TEXT_ALIGN_CENTER, 0);
      ui::set_text(range_labels_[i], plugin_->text(RANGE_LABELS[i]));
      lv_obj_remove_flag(range_labels_[i], LV_OBJ_FLAG_CLICKABLE);
      range_contexts_[i] = {this, i};
      lv_obj_add_event_cb(
          range_buttons_[i],
          [](lv_event_t *event) {
            auto *range_context = static_cast<RangeContext *>(lv_event_get_user_data(event));
            range_context->card->select_range(range_context->index);
          },
          LV_EVENT_SHORT_CLICKED, &range_contexts_[i]);
    }

    layout(context.width, context.height);
    paint_theme();
    update_reading();
    set_status(plugin_->text("history_loading"));
    request_history();
  }

  void on_tick(uint32_t) override {
    update_reading();
    if (request_id_ != 0 && esphome::millis() - request_started_at_ >= 8000) {
      ESP_LOGE(TAG, "History request for %s timed out", entity_.c_str());
      request_id_ = 0;
      set_status(plugin_->text("history_unavailable"));
      return;
    }
    const uint32_t now = tessera::epoch();
    float current = NAN;
    if (!co2_ && point_count_ > 0 && now > last_live_sample_at_ &&
        now - last_live_sample_at_ >= LIVE_SAMPLE_SECONDS &&
        current_value(current)) {
      append_point(now, current);
      last_live_sample_at_ = now;
      draw_graph();
    }
  }

  void on_state(JsonObjectConst data) override {
    if (!co2_) return;
    live_value_ = data["state"] | "--";
    unit_ = data["attributes"]["unit_of_measurement"] | "kg";
    update_reading();
    float current = NAN;
    const uint32_t now = tessera::epoch();
    if (point_count_ > 0 && current_value(current) && now != 0) {
      append_point(now, current);
      last_live_sample_at_ = now;
      draw_graph();
    }
  }

  void on_theme() override {
    paint_theme();
  }

  void on_message(JsonObjectConst message) {
    if (request_id_ == 0 || (message["re"] | 0u) != request_id_) return;
    request_id_ = 0;
    request_started_at_ = 0;
    if (!(message["ok"] | false)) {
      const char *error = message["error"] | "unknown";
      ESP_LOGE(TAG, "History request for %s failed: %s", entity_.c_str(), error);
      set_status(plugin_->text("history_unavailable"));
      return;
    }

    JsonArrayConst states;
    const JsonVariantConst result = message["result"];
    if (result.is<JsonArrayConst>()) {
      const JsonArrayConst response = result.as<JsonArrayConst>();
      if (response.size() == 0) {
        set_status(plugin_->text("history_no_data"));
        return;
      }
      const JsonVariantConst first = response[0];
      states = first.is<JsonArrayConst>() ? first.as<JsonArrayConst>() : response;
    } else if (result.is<JsonObjectConst>()) {
      const JsonObjectConst entities = result.as<JsonObjectConst>();
      const JsonVariantConst entity_states = entities[entity_.c_str()];
      if (entity_states.is<JsonArrayConst>()) {
        states = entity_states.as<JsonArrayConst>();
      } else if (entities.size() == 0) {
        ESP_LOGW(TAG, "History for %s is empty or not readable by Home Assistant", entity_.c_str());
        set_status(plugin_->text("history_no_data"));
        return;
      } else {
        size_t array_count = 0;
        JsonArrayConst only_array;
        for (JsonPairConst pair : entities) {
          const JsonVariantConst value = pair.value();
          ESP_LOGW(TAG, "History response key '%s' has %s", pair.key().c_str(),
                   value.is<JsonArrayConst>() ? "an array" : "a non-array value");
          if (value.is<JsonArrayConst>()) {
            ++array_count;
            only_array = value.as<JsonArrayConst>();
          }
        }
        if (array_count == 1) {
          ESP_LOGW(TAG, "Using the only state list returned for %s", entity_.c_str());
          states = only_array;
        } else {
          ESP_LOGE(TAG, "History response for %s did not contain its state list", entity_.c_str());
          set_status(plugin_->text("history_unavailable"));
          return;
        }
      }
    } else {
      ESP_LOGE(TAG, "History response for %s did not contain a state list", entity_.c_str());
      set_status(plugin_->text("history_unavailable"));
      return;
    }

    point_count_ = 0;
    for (JsonVariantConst item : states) {
      const JsonObjectConst state = item.as<JsonObjectConst>();
      JsonVariantConst state_value = state["state"];
      if (state_value.isUnbound()) state_value = state["s"];
      float value = NAN;
      if (state_value.is<const char *>()) {
        const char *text = state_value.as<const char *>();
        char *end = nullptr;
        value = text == nullptr ? NAN : std::strtof(text, &end);
        if (text == nullptr || end == text || (end != nullptr && *end != '\0')) value = NAN;
      } else if (state_value.is<float>() || state_value.is<double>() || state_value.is<int>()) {
        value = state_value.as<float>();
      }

      uint32_t time = 0;
      if (std::isfinite(value) &&
          (parse_timestamp(state["last_changed"], time) || parse_timestamp(state["last_updated"], time) ||
           parse_timestamp(state["lc"], time) || parse_timestamp(state["lu"], time))) {
        append_point(time, value);
      }
    }

    if (point_count_ == 0) {
      set_status(plugin_->text("history_no_data"));
      return;
    }
    const uint32_t now = tessera::epoch();
    float current = NAN;
    if (current_value(current) && now != 0) append_point(now, current);
    last_live_sample_at_ = now;
    set_hidden(status_label_, true);
    draw_graph();
  }

 private:
  struct RangeContext {
    KegHistoryCard *card{};
    size_t index{};
  };
  struct HistoryPoint {
    uint32_t time{};
    float value{};
  };

  static constexpr size_t RANGE_COUNT = 3;
  static constexpr size_t MAX_POINTS = 64;
  static constexpr uint32_t LIVE_SAMPLE_SECONDS = 10;
  static constexpr uint32_t RANGES[RANGE_COUNT] = {3600, 86400, 604800};
  static constexpr const char *RANGE_LABELS[RANGE_COUNT] = {
      "history_1_hour", "history_24_hours", "history_1_week"};

  static bool parse_timestamp(const char *text, uint32_t &result) {
    if (text == nullptr || text[0] == '\0') return false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, parsed = 0;
    if (std::sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second,
                    &parsed) != 6 ||
        month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
        second < 0 || second > 60) {
      return false;
    }
    if (text[parsed] == '.') {
      ++parsed;
      while (text[parsed] >= '0' && text[parsed] <= '9') ++parsed;
    }

    int adjusted_year = year - (month <= 2 ? 1 : 0);
    const int era = (adjusted_year >= 0 ? adjusted_year : adjusted_year - 399) / 400;
    const unsigned year_of_era = static_cast<unsigned>(adjusted_year - era * 400);
    const int adjusted_month = month + (month > 2 ? -3 : 9);
    const unsigned day_of_year = static_cast<unsigned>((153 * adjusted_month + 2) / 5 + day - 1);
    const unsigned day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    int64_t seconds = static_cast<int64_t>(era) * 146097 + day_of_era - 719468;
    seconds = seconds * 86400 + hour * 3600 + minute * 60 + second;

    if (text[parsed] == '+' || text[parsed] == '-') {
      const int sign = text[parsed] == '+' ? 1 : -1;
      int offset_hour = 0, offset_minute = 0;
      if (std::sscanf(text + parsed + 1, "%2d:%2d", &offset_hour, &offset_minute) != 2 || offset_hour > 23 ||
          offset_minute > 59) {
        return false;
      }
      seconds -= sign * (offset_hour * 3600 + offset_minute * 60);
    } else if (text[parsed] != '\0' && text[parsed] != 'Z') {
      return false;
    }
    if (seconds < 0 || seconds > UINT32_MAX) return false;
    result = static_cast<uint32_t>(seconds);
    return true;
  }

  static bool parse_timestamp(JsonVariantConst timestamp, uint32_t &result) {
    if (timestamp.is<const char *>()) return parse_timestamp(timestamp.as<const char *>(), result);
    if (!(timestamp.is<double>() || timestamp.is<float>() || timestamp.is<int>() || timestamp.is<unsigned int>() ||
          timestamp.is<long>() || timestamp.is<unsigned long>())) {
      return false;
    }
    const double seconds = timestamp.as<double>();
    if (!std::isfinite(seconds) || seconds < 0 || seconds > UINT32_MAX) return false;
    result = static_cast<uint32_t>(seconds);
    return true;
  }

  static void set_hidden(lv_obj_t *object, bool hidden) {
    const bool is_hidden = lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN);
    if (hidden && !is_hidden) lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    if (!hidden && is_hidden) lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
  }

  void layout(int width, int height) {
    const int margin = ui::px(16);
    const int value_height = ui::line_height(Font::VALUE);
    const int button_width = ui::px(92);
    const int button_height = ui::px(36);
    lv_obj_set_size(reading_, width - margin * 2 - button_width - ui::px(8), value_height);
    lv_obj_set_pos(reading_, margin, 0);
    lv_obj_set_size(action_button_, button_width, button_height);
    lv_obj_set_pos(action_button_, width - margin - button_width, 0);
    const int action_label_width = button_width - ui::px(12);
    const int action_label_height = ui::line_height(Font::BODY);
    lv_obj_set_size(action_label_, action_label_width, action_label_height);
    lv_obj_set_pos(action_label_, ui::px(6), (button_height - action_label_height) / 2);

    const int range_height = ui::px(42);
    const int graph_y = value_height + ui::px(12);
    const int graph_height = std::max(ui::px(80), height - graph_y - range_height - ui::px(8));
    lv_obj_set_size(graph_panel_, width - margin * 2, graph_height);
    lv_obj_set_pos(graph_panel_, margin, graph_y);
    const int range_y = graph_y + graph_height + ui::px(8);
    lv_obj_set_size(range_panel_, width - margin * 2, range_height);
    lv_obj_set_pos(range_panel_, margin, range_y);
    lv_obj_set_style_border_width(range_panel_, ui::px(1), 0);

    const int chart_left = ui::px(68);
    const int chart_right = ui::px(10);
    const int chart_top = ui::px(14);
    const int chart_bottom = ui::px(34);
    plot_x_ = chart_left;
    plot_y_ = chart_top;
    plot_width_ = std::max(ui::px(30), width - margin * 2 - chart_left - chart_right);
    plot_height_ = std::max(ui::px(30), graph_height - chart_top - chart_bottom);
    for (size_t i = 0; i < grid_lines_.size(); ++i) {
      const int y = plot_y_ + static_cast<int>(i) * plot_height_ / 2;
      lv_obj_set_size(grid_lines_[i], plot_width_, ui::px(1));
      lv_obj_set_pos(grid_lines_[i], plot_x_, y);
    }
    lv_obj_set_size(line_, plot_width_, plot_height_);
    lv_obj_set_pos(line_, plot_x_, plot_y_);
    lv_obj_set_size(marker_, ui::px(8), ui::px(8));

    const int axis_label_width = chart_left - ui::px(8);
    const int axis_label_height = ui::line_height(Font::BODY);
    lv_obj_set_size(maximum_label_, axis_label_width, axis_label_height);
    lv_obj_set_pos(maximum_label_, ui::px(4), plot_y_ - axis_label_height / 2);
    lv_obj_set_size(minimum_label_, axis_label_width, axis_label_height);
    lv_obj_set_pos(minimum_label_, ui::px(4), plot_y_ + plot_height_ - axis_label_height / 2);
    lv_obj_set_size(start_label_, plot_width_ / 2, axis_label_height);
    lv_obj_set_pos(start_label_, plot_x_, graph_height - axis_label_height - ui::px(4));
    lv_obj_set_size(end_label_, plot_width_ / 2, axis_label_height);
    lv_obj_set_pos(end_label_, plot_x_ + plot_width_ / 2, graph_height - axis_label_height - ui::px(4));
    lv_obj_set_style_text_align(end_label_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_size(status_label_, width - margin * 2 - ui::px(24), ui::line_height(Font::BODY_LARGE));
    lv_obj_set_pos(status_label_, ui::px(12), (graph_height - ui::line_height(Font::BODY_LARGE)) / 2);

    const int inset = ui::px(4);
    const int button_gap = ui::px(2);
    const int cell_width = (width - margin * 2 - inset * 2 - button_gap * (RANGE_COUNT - 1)) / RANGE_COUNT;
    for (size_t i = 0; i < RANGE_COUNT; ++i) {
      const int x = inset + static_cast<int>(i) * (cell_width + button_gap);
      lv_obj_set_size(range_buttons_[i], cell_width, range_height - inset * 2);
      lv_obj_set_pos(range_buttons_[i], x, inset);
      const int label_height = ui::line_height(Font::BODY);
      lv_obj_set_size(range_labels_[i], cell_width - ui::px(4), label_height);
      lv_obj_set_pos(range_labels_[i], ui::px(2), (range_height - inset * 2 - label_height) / 2);
    }
    update_time_labels();
  }

  void update_time_labels() {
    const int range_index = static_cast<int>(selected_range_);
    ui::set_text(start_label_, plugin_->text(range_index == 0 ? "history_1_hour_ago"
                                                              : range_index == 1 ? "history_24_hours_ago"
                                                                                 : "history_1_week_ago"));
    ui::set_text(end_label_, plugin_->text("history_now"));
  }

  void update_reading() {
    if (co2_) {
      std::string text = live_value_.empty() || live_value_ == "unknown" || live_value_ == "unavailable"
                             ? "--"
                             : live_value_;
      if (!unit_.empty()) text += " " + unit_;
      ui::set_text(reading_, text);
      return;
    }

    sensor::Sensor *sensor = plugin_->volume(keg2_);
    const float volume = sensor == nullptr ? NAN : sensor->state;
    char text[24];
    if (std::isfinite(volume)) {
      if (volume >= 0.0f && volume < 1.0f) {
        std::snprintf(text, sizeof(text), "%.0f mL", volume * 1000.0f);
      } else {
        std::snprintf(text, sizeof(text), "%.1f L", volume);
      }
    } else {
      std::snprintf(text, sizeof(text), "-- L");
    }
    ui::set_text(reading_, text);
  }

  bool current_value(float &value) const {
    if (!co2_) {
      sensor::Sensor *sensor = plugin_->volume(keg2_);
      if (sensor == nullptr || !std::isfinite(sensor->state)) return false;
      value = sensor->state;
      return true;
    }
    if (live_value_.empty() || live_value_ == "unknown" || live_value_ == "unavailable") return false;
    char *end = nullptr;
    value = std::strtof(live_value_.c_str(), &end);
    return end != live_value_.c_str() && end != nullptr && *end == '\0' && std::isfinite(value);
  }

  void set_status(const char *text) {
    ui::set_text(status_label_, text);
    set_hidden(status_label_, false);
    set_hidden(line_, true);
    set_hidden(marker_, true);
    set_hidden(maximum_label_, true);
    set_hidden(minimum_label_, true);
    set_hidden(start_label_, true);
    set_hidden(end_label_, true);
    for (lv_obj_t *grid : grid_lines_) set_hidden(grid, true);
  }

  void request_history() {
    request_id_ = 0;
    request_started_at_ = 0;
    const uint32_t now = tessera::epoch();
    const uint32_t range = RANGES[selected_range_];
    if (now == 0 || now < range || entity_.empty()) {
      ESP_LOGE(TAG, "Cannot request history for %s: the screen clock or entity is unavailable", entity_.c_str());
      set_status(plugin_->text("history_unavailable"));
      return;
    }

    const std::time_t start = static_cast<std::time_t>(now - range);
    const std::time_t end = static_cast<std::time_t>(now);
    std::tm start_tm{};
    std::tm end_tm{};
    if (gmtime_r(&start, &start_tm) == nullptr || gmtime_r(&end, &end_tm) == nullptr) {
      ESP_LOGE(TAG, "Could not format the history time range for %s", entity_.c_str());
      set_status(plugin_->text("history_unavailable"));
      return;
    }
    char start_text[25];
    char end_text[25];
    if (std::strftime(start_text, sizeof(start_text), "%Y-%m-%dT%H:%M:%SZ", &start_tm) == 0 ||
        std::strftime(end_text, sizeof(end_text), "%Y-%m-%dT%H:%M:%SZ", &end_tm) == 0) {
      ESP_LOGE(TAG, "Could not format the history time range for %s", entity_.c_str());
      set_status(plugin_->text("history_unavailable"));
      return;
    }

    JsonDocument request;
    request["ask"] = "history/history_during_period";
    request["data"]["start_time"] = start_text;
    request["data"]["end_time"] = end_text;
    request["data"]["entity_ids"][0] = entity_;
    request["data"]["minimal_response"] = true;
    request["data"]["no_attributes"] = true;
    request["data"]["significant_changes_only"] = true;
    request_id_ = tessera::send(plugin_, request.as<JsonObjectConst>());
    if (request_id_ == 0) {
      ESP_LOGE(TAG, "Could not send history request for %s", entity_.c_str());
      set_status(plugin_->text("history_unavailable"));
    } else {
      request_started_at_ = esphome::millis();
    }
  }

  void append_point(uint32_t time, float value) {
    if (point_count_ == points_.size()) {
      const size_t reduced_count = (point_count_ + 1) / 2;
      for (size_t i = 0; i < reduced_count; ++i) points_[i] = points_[i * 2];
      point_count_ = reduced_count;
    }
    points_[point_count_++] = {time, value};
  }

  void draw_graph() {
    float minimum = points_[0].value;
    float maximum = points_[0].value;
    for (size_t i = 1; i < point_count_; ++i) {
      minimum = std::min(minimum, points_[i].value);
      maximum = std::max(maximum, points_[i].value);
    }
    if (maximum - minimum < 0.001f) {
      const float padding = std::max(0.1f, std::abs(maximum) * 0.02f);
      minimum -= padding;
      maximum += padding;
    }
    char axis_text[20];
    const char *axis_unit = co2_ ? unit_.c_str() : "L";
    std::snprintf(axis_text, sizeof(axis_text), "%.1f %s", maximum, axis_unit);
    ui::set_text(maximum_label_, axis_text);
    std::snprintf(axis_text, sizeof(axis_text), "%.1f %s", minimum, axis_unit);
    ui::set_text(minimum_label_, axis_text);

    const uint32_t range = RANGES[selected_range_];
    const uint32_t end_time = tessera::epoch();
    const uint32_t start_time = end_time > range ? end_time - range : 0;
    for (size_t i = 0; i < point_count_; ++i) {
      const uint32_t elapsed = points_[i].time > start_time ? points_[i].time - start_time : 0;
      const float x_fraction = std::clamp(static_cast<float>(elapsed) / static_cast<float>(range), 0.0f, 1.0f);
      const float y_fraction = std::clamp((points_[i].value - minimum) / (maximum - minimum), 0.0f, 1.0f);
      plot_points_[i].x = static_cast<int32_t>(std::lround(x_fraction * plot_width_));
      plot_points_[i].y = static_cast<int32_t>(std::lround((1.0f - y_fraction) * plot_height_));
    }

    set_hidden(status_label_, true);
    for (lv_obj_t *grid : grid_lines_) set_hidden(grid, false);
    if (point_count_ > 1) {
      lv_line_set_points(line_, plot_points_.data(), static_cast<uint32_t>(point_count_));
      set_hidden(line_, false);
      set_hidden(marker_, true);
    } else {
      set_hidden(line_, true);
      lv_obj_set_pos(marker_, plot_x_ + plot_points_[0].x - ui::px(4), plot_y_ + plot_points_[0].y - ui::px(4));
      set_hidden(marker_, false);
    }
    set_hidden(maximum_label_, false);
    set_hidden(minimum_label_, false);
    set_hidden(start_label_, false);
    set_hidden(end_label_, false);
  }

  void select_range(size_t index) {
    if (index >= RANGE_COUNT || selected_range_ == index) return;
    selected_range_ = index;
    point_count_ = 0;
    last_live_sample_at_ = 0;
    update_time_labels();
    paint_theme();
    set_status(plugin_->text("history_loading"));
    request_history();
  }

  void paint_theme() {
    ui::set_color(reading_, theme::INK);
    ui::set_color(maximum_label_, theme::MUTED);
    ui::set_color(minimum_label_, theme::MUTED);
    ui::set_color(start_label_, theme::MUTED);
    ui::set_color(end_label_, theme::MUTED);
    ui::set_color(status_label_, theme::MUTED);
    lv_obj_set_style_bg_color(action_button_, ui::color(theme::CARD), 0);
    lv_obj_set_style_border_color(action_button_, ui::color(theme::ACCENT), 0);
    ui::set_color(action_label_, theme::ACCENT);
    lv_obj_set_style_bg_color(graph_panel_, ui::color(theme::CARD), 0);
    lv_obj_set_style_border_color(range_panel_, ui::color(theme::MUTED), 0);
    lv_obj_set_style_line_color(line_, ui::color(theme::ACCENT), 0);
    lv_obj_set_style_bg_color(marker_, ui::color(theme::ACCENT), 0);
    for (lv_obj_t *grid : grid_lines_) lv_obj_set_style_bg_color(grid, ui::color(theme::MUTED), 0);
    for (size_t i = 0; i < RANGE_COUNT; ++i) {
      const bool selected = i == selected_range_;
      lv_obj_set_style_bg_opa(range_buttons_[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_bg_color(range_buttons_[i], ui::color(selected ? theme::ACCENT : theme::CARD), 0);
      ui::set_color(range_labels_[i], selected ? theme::ON_ACCENT : theme::INK_SOFT);
    }
  }

  void open_actions() {
    const char *title = plugin_->text(co2_ ? "co2_actions" : keg2_ ? "keg_2_actions" : "keg_1_actions");
    if (!tessera::open_card(plugin_->plugin_id(), action_card_id_.c_str(), action_entity_, tile_, title)) {
      ESP_LOGE(TAG, "Could not open actions for %s", action_entity_.c_str());
    }
  }

  KegTap *plugin_;
  std::string entity_;
  std::string action_entity_;
  std::string action_card_id_;
  std::string live_value_;
  std::string unit_;
  bool keg2_{};
  bool co2_{};
  int tile_{-1};
  uint32_t request_id_{};
  uint32_t request_started_at_{};
  uint32_t last_live_sample_at_{};
  size_t selected_range_{1};
  size_t point_count_{};
  int plot_x_{};
  int plot_y_{};
  int plot_width_{};
  int plot_height_{};
  std::array<HistoryPoint, MAX_POINTS> points_{};
  std::array<lv_point_precise_t, MAX_POINTS> plot_points_{};
  std::array<lv_obj_t *, 3> grid_lines_{};
  std::array<lv_obj_t *, RANGE_COUNT> range_buttons_{};
  std::array<lv_obj_t *, RANGE_COUNT> range_labels_{};
  std::array<RangeContext, RANGE_COUNT> range_contexts_{};
  lv_obj_t *reading_{};
  lv_obj_t *action_button_{};
  lv_obj_t *action_label_{};
  lv_obj_t *graph_panel_{};
  lv_obj_t *range_panel_{};
  lv_obj_t *maximum_label_{};
  lv_obj_t *minimum_label_{};
  lv_obj_t *start_label_{};
  lv_obj_t *end_label_{};
  lv_obj_t *status_label_{};
  lv_obj_t *line_{};
  lv_obj_t *marker_{};
};

constexpr uint32_t KegHistoryCard::RANGES[KegHistoryCard::RANGE_COUNT];
constexpr const char *KegHistoryCard::RANGE_LABELS[KegHistoryCard::RANGE_COUNT];

class KegActionsCard : public tessera::Card {
 public:
  explicit KegActionsCard(const KegTap *plugin, bool co2 = false) : plugin_(plugin), co2_(co2) {}

  void open(const tessera::CardContext &context) override {
    entity_ = context.entity;
    current_.clear();

    const int margin = ui::px(16);
    const int inset = ui::px(6);
    const int gap = ui::px(4);
    const int option_count = static_cast<int>(OPTION_COUNT);
    const int row_gaps_height = (option_count - 1) * gap;
    const int available_height = std::max(ui::px(1), context.height - margin * 2);
    const int row_height = std::max(
        ui::px(1), std::min(ui::px(48), (available_height - inset * 2 - row_gaps_height) / option_count));
    const int panel_width = std::max(ui::px(1), std::min(context.width - margin * 2, ui::px(440)));
    const int panel_height = inset * 2 + option_count * row_height + row_gaps_height;
    const int panel_x = (context.width - panel_width) / 2;
    const int panel_y = std::max(ui::px(8), (context.height - panel_height) / 2);

    panel_ = ui::block(context.parent, theme::CARD);
    lv_obj_set_size(panel_, panel_width, panel_height);
    lv_obj_set_pos(panel_, panel_x, panel_y);
    lv_obj_set_style_radius(panel_, ui::px(14), 0);

    for (size_t i = 0; i < OPTION_COUNT; ++i) {
      lv_obj_t *row = ui::block(panel_, theme::CARD);
      lv_obj_set_size(row, panel_width - inset * 2, row_height);
      lv_obj_set_pos(row, inset, inset + static_cast<int>(i) * (row_height + gap));
      lv_obj_set_style_radius(row, ui::px(8), 0);
      lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);

      lv_obj_t *label = ui::label(row, Font::BODY_LARGE, theme::INK);
      ui::set_text(label, plugin_->text(options()[i].label));
      const int label_height = ui::line_height(Font::BODY_LARGE);
      const int side = ui::px(12);
      lv_obj_set_size(label, panel_width - inset * 2 - side * 2, label_height);
      lv_obj_set_pos(label, side, (row_height - label_height) / 2);
      lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);

      lv_obj_t *check = ui::label(row, Font::ICON_SMALL, theme::ACCENT);
      ui::set_text(check, ui::icon(CHECK_ICON));
      const int check_width = ui::text_width(ui::icon(CHECK_ICON), Font::ICON_SMALL);
      const int check_height = ui::line_height(Font::ICON_SMALL);
      lv_obj_set_size(check, check_width, check_height);
      lv_obj_set_pos(check, panel_width - inset * 2 - side - check_width, (row_height - check_height) / 2);
      lv_obj_remove_flag(check, LV_OBJ_FLAG_CLICKABLE);

      rows_[i] = row;
      checks_[i] = check;
      row_contexts_[i] = {this, i};
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *event) {
            auto *row_context = static_cast<RowContext *>(lv_event_get_user_data(event));
            row_context->card->choose(row_context->index);
          },
          LV_EVENT_SHORT_CLICKED, &row_contexts_[i]);
    }
    paint_rows();
  }

  void on_theme() override {
    paint_rows();
  }

 private:
  struct ActionOption {
    const char *value;
    const char *label;
  };
  struct RowContext {
    KegActionsCard *card;
    size_t index;
  };

  static constexpr size_t OPTION_COUNT = 5;
  static constexpr ActionOption OPTIONS[OPTION_COUNT] = {
      {"Idle", "action_idle"},
      {"Zero Scale", "action_zero_scale"},
      {"Calibrate", "action_calibrate"},
      {"Set Empty Keg", "action_set_empty_keg"},
      {"Reset to Defaults", "action_reset_defaults"},
  };
  static constexpr ActionOption CO2_OPTIONS[OPTION_COUNT] = {
      {"Idle", "action_idle"},
      {"Zero Scale", "action_zero_scale"},
      {"Calibrate", "action_calibrate"},
      {"Set Empty Cylinder", "action_set_empty_cylinder"},
      {"Reset to Defaults", "action_reset_defaults"},
  };

  const ActionOption *options() const {
    return co2_ ? CO2_OPTIONS : OPTIONS;
  }

  void choose(size_t index) {
    if (index >= OPTION_COUNT) return;
    JsonDocument fields;
    fields["option"] = options()[index].value;
    if (!tessera::action("select.select_option", entity_, fields)) {
      ESP_LOGE(TAG, "Could not send select.select_option to %s with option %s", entity_.c_str(),
               options()[index].value);
      return;
    }
    ESP_LOGI(TAG, "Requested select.select_option for %s with option %s", entity_.c_str(), options()[index].value);
    current_ = options()[index].value;
    paint_rows();
  }

  void paint_rows() {
    lv_obj_set_style_bg_color(panel_, ui::color(theme::CARD), 0);
    for (size_t i = 0; i < OPTION_COUNT; ++i) {
      const bool selected = current_ == options()[i].value;
      lv_obj_set_style_bg_opa(rows_[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_bg_color(rows_[i], ui::color(selected ? theme::ACCENT_TINT : theme::CARD), 0);
      ui::set_color(checks_[i], selected ? theme::ACCENT : theme::CARD);
      set_hidden(checks_[i], !selected);
    }
  }

  static void set_hidden(lv_obj_t *obj, bool hidden) {
    const bool is_hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (hidden && !is_hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (!hidden && is_hidden) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }

  const KegTap *plugin_;
  bool co2_{};
  std::string entity_;
  std::string current_ = "Idle";
  lv_obj_t *panel_{};
  std::array<lv_obj_t *, OPTION_COUNT> rows_{};
  std::array<lv_obj_t *, OPTION_COUNT> checks_{};
  std::array<RowContext, OPTION_COUNT> row_contexts_{};
};

constexpr KegActionsCard::ActionOption KegActionsCard::OPTIONS[KegActionsCard::OPTION_COUNT];
constexpr KegActionsCard::ActionOption KegActionsCard::CO2_OPTIONS[KegActionsCard::OPTION_COUNT];

void KegTap::setup() {
  add_tile("keg1", [this]() { return new KegTile(this, false); });
  add_tile("keg2", [this]() { return new KegTile(this, true); });
  add_tile("co2", [this]() { return new Co2Tile(this); });
  add_card("history", [this]() { return new KegHistoryCard(this); });
  add_card("actions", [this]() { return new KegActionsCard(this); });
  add_card("co2_actions", [this]() { return new KegActionsCard(this, true); });
}

bool KegTap::open_history(bool keg2, const std::string &history_entity, const std::string &action_entity, int tile,
                          const std::string &title) {
  history_keg2_ = keg2;
  history_co2_ = false;
  history_action_entity_ = action_entity;
  history_action_card_id_ = "actions";
  history_live_value_.clear();
  history_unit_.clear();
  if (!tessera::open_card(plugin_id(), "history", history_entity, tile, title)) {
    ESP_LOGE(TAG, "Could not open history for %s", history_entity.c_str());
    return false;
  }
  return true;
}

bool KegTap::open_co2_history(const std::string &history_entity, const std::string &action_entity, int tile,
                              const std::string &title, const std::string &value, const std::string &unit) {
  history_keg2_ = false;
  history_co2_ = true;
  history_action_entity_ = action_entity;
  history_action_card_id_ = "co2_actions";
  history_live_value_ = value;
  history_unit_ = unit;
  if (!tessera::open_card(plugin_id(), "history", history_entity, tile, title)) {
    ESP_LOGE(TAG, "Could not open CO2 history for %s", history_entity.c_str());
    return false;
  }
  return true;
}

void KegTap::clear_history_card(const KegHistoryCard *card) {
  if (history_card_ == card) history_card_ = nullptr;
}

void KegTap::on_message(JsonObjectConst message) {
  if (history_card_ != nullptr) history_card_->on_message(message);
}

bool KegTap::settings(tessera::SettingsPage &page) {
  page.number(text("setting_keg1_full_capacity"), 2, 50, 1, " L",
              [this]() { return full_capacity_liters(false); },
              [this](int value) { set_full_capacity_liters(false, value); });
  page.number(text("setting_keg2_full_capacity"), 2, 50, 1, " L",
              [this]() { return full_capacity_liters(true); },
              [this](int value) { set_full_capacity_liters(true, value); });
  return true;
}

void KegTap::set_full_capacity_liters(bool keg2, int value) {
  number::Number *capacity_number = capacity(keg2);
  if (capacity_number == nullptr) {
    ESP_LOGE(TAG, "Cannot set Keg %u capacity: number entity is not configured", keg2 ? 2 : 1);
    return;
  }
  capacity_number->make_call().set_value(static_cast<float>(std::clamp(value, 2, 50))).perform();
}

}  // namespace esphome::keg_tap
