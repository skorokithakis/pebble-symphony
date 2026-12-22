#include "view.h"
#include "icons.h"

#define REFRESH_INTERVAL_MILLISECONDS 30000

void view_set_state(View *view, ViewState state) {
  view->state = state;
  view->update(view);
}

void view_set_error(View *view, const char *message) {
  snprintf(view->error, sizeof(view->error), "%s", message);
  view_set_state(view, ViewError);
}

void view_refresh(View *view) {
  if (!connection_service_peek_pebble_app_connection()) {
    view_set_state(view, ViewNoPhone);
    return;
  }
  view->request(view);
}

void view_retry(View *view) {
  view_set_state(view, ViewLoading);
  view_refresh(view);
}

static void refresh_timer_fired(void *context) {
  View *view = context;
  view->timer = app_timer_register(REFRESH_INTERVAL_MILLISECONDS, refresh_timer_fired, view);
  // A whole interval without an answer means the phone side is not running.
  if (view->state == ViewLoading) {
    view_set_error(view, "The phone app did not answer.");
  }
  view_refresh(view);
}

void view_appear(Window *window) {
  View *view = window_get_user_data(window);
  view->timer = app_timer_register(REFRESH_INTERVAL_MILLISECONDS, refresh_timer_fired, view);
  view_refresh(view);
}

void view_disappear(Window *window) {
  View *view = window_get_user_data(window);
  app_timer_cancel(view->timer);
}

void view_draw_message(GContext *context, GRect bounds, const View *view,
                       const char *loading_title, const char *error_title,
                       const char *empty_title, const char *empty_message) {
  const char *title = empty_title;
  const char *message = empty_message;
  char retry[ERROR_SIZE + 24];
  switch (view->state) {
    case ViewLoading:
      title = loading_title;
      message = "";
      break;
    case ViewNoPhone:
      title = "No phone";
      message = "Connect your phone to see your tickets.";
      break;
    case ViewNotConfigured:
      title = "No settings";
      message = "Open Symphony's settings in the Pebble phone app.";
      break;
    case ViewError:
      title = error_title;
      snprintf(retry, sizeof(retry), "%s\nPress Select to retry.", view->error);
      message = retry;
      break;
    case ViewContent:
      break;
  }

  int16_t inset = PBL_IF_ROUND_ELSE(30, 12);
  GRect area = GRect(inset, 0, bounds.size.w - 2 * inset, bounds.size.h);
  GFont title_font = fonts_get_system_font(TITLE_FONT);
  GFont text_font = fonts_get_system_font(TEXT_FONT);
  GSize title_size = graphics_text_layout_get_content_size(
      title, title_font, area, GTextOverflowModeWordWrap, GTextAlignmentCenter);
  GSize message_size = graphics_text_layout_get_content_size(
      message, text_font, area, GTextOverflowModeWordWrap, GTextAlignmentCenter);
  int16_t text_height = title_size.h + message_size.h + 2 * ROW_PADDING;
  int16_t graphic_height = LARGE_ICON_SIZE + ROW_PADDING;
  // A long message has the screen to itself.
  if (view->state == ViewContent || graphic_height + text_height > bounds.size.h) {
    graphic_height = 0;
  }
  area.origin.y = (bounds.size.h - graphic_height - text_height + ROW_PADDING) / 2;
  if (graphic_height) {
    GPoint graphic = GPoint((bounds.size.w - LARGE_ICON_SIZE) / 2, area.origin.y);
    if (view->state == ViewLoading) {
      icon_draw_loading(context, graphic, TEXT_COLOR);
    } else {
      icon_draw(context, IconError, graphic, LARGE_ICON_SIZE, TEXT_COLOR);
    }
    area.origin.y += graphic_height;
  }
  area.size.h = title_size.h + ROW_PADDING;
  graphics_context_set_text_color(context, TEXT_COLOR);
  graphics_draw_text(context, title, title_font, area, GTextOverflowModeWordWrap,
                     GTextAlignmentCenter, NULL);
  area.origin.y += area.size.h;
  area.size.h = message_size.h + ROW_PADDING;
  graphics_draw_text(context, message, text_font, area, GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, NULL);
}
