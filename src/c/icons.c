#include "icons.h"
#include "view.h"

#define LOADING_FRAME_MILLISECONDS 100
#define LOADING_THICKNESS 4
#define UNREAD_RADIUS 4
#define MARKER_GAP 4

static AppTimer *s_frame_timer;

static bool ends_with(const char *text, const char *ending) {
  size_t length = strlen(text);
  size_t ending_length = strlen(ending);
  return length >= ending_length && strcmp(text + length - ending_length, ending) == 0;
}

Icon icon_for_ticket(const char *label) {
  if (ends_with(label, "· Needs Input")) {
    return IconNeedsInput;
  }
  if (ends_with(label, "· QA")) {
    return IconQuality;
  }
  return ends_with(label, "· In Progress") ? IconInProgress : IconNone;
}

Icon icon_for_comment(const char *label) {
  bool comment = strncmp(label, "Agent ·", strlen("Agent ·")) == 0 ||
                 strncmp(label, "You ·", strlen("You ·")) == 0;
  return comment ? IconReply : IconNone;
}

void icon_draw(GContext *context, Icon icon, GPoint origin, int16_t size, GColor color) {
  int16_t scale = size / ICON_SIZE;
  // A point on the grid of the small icon.
  #define AT(column, row) GPoint(origin.x + (column) * scale, origin.y + (row) * scale)
  #define DOT(column, row) \
    GRect(origin.x + (column) * scale, origin.y + (row) * scale, 2 * scale, 2 * scale)
  graphics_context_set_stroke_color(context, color);
  graphics_context_set_fill_color(context, color);
  graphics_context_set_stroke_width(context, scale + 1);
  switch (icon) {
    case IconNeedsInput:
      graphics_draw_circle(context, AT(7, 7), 6 * scale);
      graphics_draw_line(context, AT(7, 4), AT(7, 7));
      graphics_fill_rect(context, DOT(6, 9), 0, GCornerNone);
      break;
    case IconQuality:
      graphics_draw_circle(context, AT(6, 6), 4 * scale);
      graphics_draw_line(context, AT(9, 9), AT(13, 13));
      break;
    case IconInProgress:
      graphics_draw_circle(context, AT(7, 7), 6 * scale);
      graphics_fill_radial(context, GRect(origin.x, origin.y, size + 1, size + 1),
                           GOvalScaleModeFitCircle, size / 2, 0, TRIG_MAX_ANGLE / 2);
      break;
    case IconReply:
      graphics_fill_rect(context, GRect(origin.x, origin.y + scale, size, 9 * scale), 3 * scale,
                         GCornersAll);
      for (int row = 0; row < 4 * scale; row++) {
        graphics_fill_rect(context, GRect(origin.x + 3 * scale, origin.y + 10 * scale + row,
                                          4 * scale - row, 1), 0, GCornerNone);
      }
      break;
    case IconError:
      // Thinner than the rest, or the small triangle fills in around its mark.
      graphics_context_set_stroke_width(context, 2 * scale - 1);
      graphics_draw_line(context, AT(7, 1), AT(1, 12));
      graphics_draw_line(context, AT(7, 1), AT(13, 12));
      graphics_draw_line(context, AT(1, 12), AT(13, 12));
      graphics_draw_line(context, AT(7, 5), AT(7, 7));
      graphics_fill_rect(context, DOT(6, 9), 0, GCornerNone);
      break;
    case IconNone:
      break;
  }
  #undef AT
  #undef DOT
}

// Holds no pointer to a window or a layer, either of which may be gone by now.
static void next_frame(void *context) {
  s_frame_timer = NULL;
  // There is no top window if Back closed the last one and the app is about to exit.
  Window *top = window_stack_get_top_window();
  if (top) {
    layer_mark_dirty(window_get_root_layer(top));
  }
}

void icon_draw_loading(GContext *context, GPoint origin, GColor color) {
  uint16_t milliseconds = time_ms(NULL, NULL);
  int32_t start = TRIG_MAX_ANGLE * milliseconds / 1000;
  graphics_context_set_fill_color(context, color);
  graphics_fill_radial(context,
                       GRect(origin.x, origin.y, LARGE_ICON_SIZE, LARGE_ICON_SIZE),
                       GOvalScaleModeFitCircle, LOADING_THICKNESS, start,
                       start + TRIG_MAX_ANGLE * 3 / 4);
  if (!s_frame_timer) {
    s_frame_timer = app_timer_register(LOADING_FRAME_MILLISECONDS, next_frame, NULL);
  }
}

int16_t label_lay_out(GContext *context, const char *text, Icon icon, bool unread, GRect box,
                      GTextAlignment alignment, GColor color) {
  int16_t unread_width = unread ? 2 * UNREAD_RADIUS + MARKER_GAP : 0;
  int16_t markers = unread_width + (icon == IconNone ? 0 : ICON_SIZE + MARKER_GAP);
  GFont font = fonts_get_system_font(LABEL_FONT);
  GRect text_box = GRect(box.origin.x + markers, box.origin.y, box.size.w - markers, box.size.h);
  GSize size = graphics_text_layout_get_content_size(
      text, font, text_box, GTextOverflowModeTrailingEllipsis, alignment);
  if (!context) {
    return size.h;
  }
  if (alignment == GTextAlignmentCenter) {
    text_box.origin.x += (text_box.size.w - size.w) / 2;
    text_box.size.w = size.w;
  }
  int16_t left = text_box.origin.x - markers;
  // The middle of the capitals on the first line.
  int16_t middle = box.origin.y + META_HEIGHT / 2 + 1;
  if (unread) {
    graphics_context_set_fill_color(context, color);
    graphics_fill_circle(context, GPoint(left + UNREAD_RADIUS, middle), UNREAD_RADIUS);
  }
  icon_draw(context, icon, GPoint(left + unread_width, middle - ICON_SIZE / 2), ICON_SIZE, color);
  graphics_context_set_text_color(context, color);
  graphics_draw_text(context, text, font, text_box, GTextOverflowModeTrailingEllipsis, alignment,
                     NULL);
  return size.h;
}
