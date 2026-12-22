#include "page.h"

#define SCROLL_REPEAT_MILLISECONDS 200
#define MAXIMUM_TEXT_HEIGHT 30000
// Finger movement in pixels below which a touch is a tap, and above which it is a swipe.
#define TAP_DISTANCE 10
#define SWIPE_DISTANCE 40

struct Page {
  Window *window;
  ScrollLayer *scroll;
  Layer *content;
  Layer *message;
  const PageHandlers *handlers;
  void *context;
  const char *heading;
  Icon heading_icon;
  const char *body;
  const char *footer;
  const View *view;
  const char *loading_title;
  const char *error_title;
  bool showing_text;
  const char *const *choices;
  uint16_t choice_count;
  uint16_t selected;
  // Where each choice starts, and where the last one ends.
  int16_t choice_tops[PAGE_MAXIMUM_CHOICES + 1];
  // Pixels scrolled down.
  int16_t offset;
  bool touching;
  GPoint touch_start;
  int16_t drag_start;
};

// The round display is narrow at its top and bottom, so the text keeps clear of them.
static int16_t side_inset(void) {
  return PBL_IF_ROUND_ELSE(34, 6);
}

static int16_t end_padding(void) {
  return PBL_IF_ROUND_ELSE(44, 4);
}

// Each step leaves some of the previous lines in view.
static int16_t scroll_step(void) {
  return PBL_IF_ROUND_ELSE(140, 170);
}

static int16_t maximum_offset(Page *page) {
  int16_t hidden = layer_get_bounds(page->content).size.h -
                   layer_get_bounds(window_get_root_layer(page->window)).size.h;
  return hidden > 0 ? hidden : 0;
}

static void scroll_to(Page *page, int16_t offset, bool animated) {
  int16_t maximum = maximum_offset(page);
  page->offset = offset < 0 ? 0 : offset > maximum ? maximum : offset;
  scroll_layer_set_content_offset(page->scroll, GPoint(0, -page->offset), animated);
}

static void past_end(Page *page, int direction) {
  if (page->handlers->past_end) {
    page->handlers->past_end(page->context, direction);
  }
}

static int16_t visible_height(Page *page) {
  return layer_get_bounds(window_get_root_layer(page->window)).size.h;
}

// The part of the screen that a choice should be within: not the narrow ends of a round one.
static int16_t choice_margin(void) {
  return PBL_IF_ROUND_ELSE(36, 0);
}

static bool choice_visible(Page *page) {
  int16_t top = page->choice_tops[page->selected] - page->offset;
  int16_t bottom = page->choice_tops[page->selected + 1] - page->offset;
  // A choice taller than the screen only has to fill it.
  return (top >= choice_margin() && bottom <= visible_height(page) - choice_margin()) ||
         (top <= choice_margin() && bottom >= visible_height(page) - choice_margin());
}

static void reveal_choice(Page *page, bool animated) {
  int16_t top = page->choice_tops[page->selected] - choice_margin();
  int16_t bottom = page->choice_tops[page->selected + 1] + choice_margin() -
                   visible_height(page);
  int16_t offset = page->offset;
  if (offset < bottom) {
    offset = bottom;
  }
  if (offset > top) {
    offset = top;
  }
  scroll_to(page, offset, animated);
}

// Scrolls through long text and tall choices before moving on to the next choice.
static void move_choice(Page *page, int direction) {
  int16_t top = page->choice_tops[page->selected] - page->offset;
  int16_t bottom = page->choice_tops[page->selected + 1] - page->offset;
  bool more_to_read = direction > 0 ?
      bottom > visible_height(page) - choice_margin() :
      top < choice_margin() && page->offset > 0;
  int next = page->selected + direction;
  if (more_to_read || next < 0 || next >= page->choice_count) {
    scroll_to(page, page->offset + direction * scroll_step(), true);
    return;
  }
  page->selected = next;
  // A tall choice is read from the end that was reached first.
  int16_t height = page->choice_tops[next + 1] - page->choice_tops[next];
  if (height > visible_height(page) - 2 * choice_margin()) {
    scroll_to(page, direction > 0 ? page->choice_tops[next] - choice_margin() :
              page->choice_tops[next + 1] + choice_margin() - visible_height(page), true);
  } else {
    reveal_choice(page, true);
  }
  layer_mark_dirty(page->content);
}

static void choose(Page *page) {
  // Never choose something that the user has not seen.
  if (page->showing_text && page->choice_count && !choice_visible(page)) {
    reveal_choice(page, true);
    return;
  }
  page->handlers->select(page->context);
}

static void go_back(Page *page) {
  if (page->handlers->back) {
    page->handlers->back(page->context);
  } else {
    window_stack_pop(true);
  }
}

static void scroll_by(Page *page, int direction) {
  if (!page->showing_text) {
    return;
  }
  if (page->choice_count) {
    move_choice(page, direction);
    return;
  }
  if (direction > 0 ? page->offset >= maximum_offset(page) : page->offset <= 0) {
    past_end(page, direction);
    return;
  }
  scroll_to(page, page->offset + direction * scroll_step(), true);
}

// Measures a piece of text at the given height, and draws it when there is a context.
static int16_t lay_out_block(GContext *context, const char *text, const char *font_key,
                             int16_t top, int16_t width, bool highlighted) {
  GTextAlignment alignment = PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft);
  GFont font = fonts_get_system_font(font_key);
  GRect box = GRect(side_inset(), top, width - 2 * side_inset(), MAXIMUM_TEXT_HEIGHT);
  box.size.h = graphics_text_layout_get_content_size(
      text, font, box, GTextOverflowModeWordWrap, alignment).h + ROW_PADDING;
  if (context) {
    if (highlighted) {
      graphics_context_set_fill_color(context, SELECTION_COLOR);
      graphics_fill_rect(context, GRect(0, top, width, box.size.h), 0, GCornerNone);
    }
    graphics_context_set_text_color(context, highlighted ? SELECTION_TEXT_COLOR : TEXT_COLOR);
    graphics_draw_text(context, text, font, box, GTextOverflowModeWordWrap, alignment, NULL);
  }
  return box.size.h;
}

// The heading is set off from what it is about by a rule.
static int16_t lay_out_heading(Page *page, GContext *context, int16_t top, int16_t width) {
  GRect box = GRect(side_inset(), top, width - 2 * side_inset(), MAXIMUM_TEXT_HEIGHT);
  int16_t height = label_lay_out(context, page->heading, page->heading_icon, false, box,
                                 PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft),
                                 TEXT_COLOR) + ROW_PADDING;
  if (context) {
    graphics_context_set_fill_color(context, TEXT_COLOR);
    graphics_fill_rect(context, GRect(side_inset(), top + height, box.size.w, 1), 0, GCornerNone);
  }
  return height + ROW_PADDING / 2;
}

// Measures the page, and draws it when there is a context. Returns the height of it all.
static int16_t lay_out(Page *page, GContext *context, int16_t width) {
  const char *texts[] = {page->body, page->footer};
  const char *fonts[] = {BODY_FONT, TEXT_FONT};
  int16_t top = end_padding();
  if (page->heading[0]) {
    top += lay_out_heading(page, context, top, width);
  }
  for (int index = 0; index < 2; index++) {
    if (texts[index][0]) {
      top += lay_out_block(context, texts[index], fonts[index], top, width, false);
    }
  }
  for (int index = 0; index < page->choice_count; index++) {
    page->choice_tops[index] = top;
    top += lay_out_block(context, page->choices[index], BODY_FONT, top, width,
                         index == page->selected);
  }
  page->choice_tops[page->choice_count] = top;
  return top + end_padding();
}

static void draw_content(Layer *layer, GContext *context) {
  Page *page = *(Page **)layer_get_data(layer);
  if (page->showing_text) {
    lay_out(page, context, layer_get_bounds(layer).size.w);
  }
}

static void draw_message(Layer *layer, GContext *context) {
  Page *page = *(Page **)layer_get_data(layer);
  if (page->view) {
    view_draw_message(context, layer_get_bounds(layer), page->view, page->loading_title,
                      page->error_title, "", "");
  }
}

static void show_layers(Page *page, bool text) {
  page->showing_text = text;
  layer_set_hidden(scroll_layer_get_layer(page->scroll), !text);
  layer_set_hidden(page->message, text);
}

static void show(Page *page, PagePosition position) {
  show_layers(page, true);
  GRect bounds = layer_get_bounds(window_get_root_layer(page->window));
  int16_t height = lay_out(page, NULL, bounds.size.w);
  layer_set_frame(page->content, GRect(0, 0, bounds.size.w, height));
  scroll_layer_set_content_size(page->scroll, GSize(bounds.size.w, height));
  layer_mark_dirty(page->content);
  scroll_to(page, position == PageTop ? 0 : position == PageEnd ? height : page->offset, false);
}

void page_show_text(Page *page, const char *heading, Icon icon, const char *body,
                    const char *footer, PagePosition position) {
  page->heading = heading;
  page->heading_icon = icon;
  page->body = body;
  page->footer = footer;
  page->choice_count = 0;
  show(page, position);
}

void page_show_choices(Page *page, const char *heading, const char *body,
                       const char *const *choices, uint16_t count, uint16_t selected,
                       PagePosition position) {
  page->heading = heading;
  page->heading_icon = IconNone;
  page->body = body;
  page->footer = "";
  page->choices = choices;
  page->choice_count = count;
  page->selected = selected;
  show(page, position);
}

uint16_t page_selected_choice(const Page *page) {
  return page->selected;
}

void page_show_message(Page *page, const View *view, const char *loading_title,
                       const char *error_title) {
  page->view = view;
  page->loading_title = loading_title;
  page->error_title = error_title;
  show_layers(page, false);
  layer_mark_dirty(page->message);
}

static void up_click(ClickRecognizerRef recognizer, void *context) {
  scroll_by(context, -1);
}

static void down_click(ClickRecognizerRef recognizer, void *context) {
  scroll_by(context, 1);
}

static void select_click(ClickRecognizerRef recognizer, void *context) {
  choose(context);
}

static void back_click(ClickRecognizerRef recognizer, void *context) {
  go_back(context);
}

static void click_config(void *context) {
  Page *page = context;
  if (page->handlers->back) {
    window_single_click_subscribe(BUTTON_ID_BACK, back_click);
  }
  window_single_repeating_click_subscribe(BUTTON_ID_UP, SCROLL_REPEAT_MILLISECONDS, up_click);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, SCROLL_REPEAT_MILLISECONDS, down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
}

// A ScrollLayer does not follow a finger by itself, and a plain window gets no tap. A swipe
// to the right is left alone: the system presses Back for it even with its bridge disabled.
static void touched(const TouchEvent *event, void *context) {
  Page *page = context;
  if (event->non_navigational) {
    return;
  }
  if (event->type == TouchEvent_Touchdown) {
    page->touching = true;
    page->touch_start = GPoint(event->x, event->y);
    page->drag_start = page->offset;
    return;
  }
  // The end of a gesture that began on another window, such as the swipe that closed it.
  if (!page->touching) {
    return;
  }
  page->touching = event->type != TouchEvent_Liftoff;
  int16_t right = event->x - page->touch_start.x;
  int16_t down = event->y - page->touch_start.y;
  bool sideways = abs(right) > abs(down);
  bool vertical = !sideways && abs(down) > TAP_DISTANCE;
  if (event->type == TouchEvent_PositionUpdate) {
    if (vertical && page->showing_text) {
      scroll_to(page, page->drag_start - down, false);
    }
  } else if (abs(right) <= TAP_DISTANCE && abs(down) <= TAP_DISTANCE) {
    if (!page->showing_text || !page->choice_count) {
      page->handlers->select(page->context);
      return;
    }
    int16_t y = event->y + page->offset;
    for (int index = 0; index < page->choice_count; index++) {
      if (y >= page->choice_tops[index] && y < page->choice_tops[index + 1]) {
        page->selected = index;
        layer_mark_dirty(page->content);
        page->handlers->select(page->context);
        return;
      }
    }
  } else if (vertical && abs(down) > SWIPE_DISTANCE && page->showing_text) {
    // Dragging on from an end.
    if (down < 0 && page->drag_start >= maximum_offset(page)) {
      past_end(page, 1);
    } else if (down > 0 && page->drag_start <= 0) {
      past_end(page, -1);
    }
  }
}

void page_appear(Page *page) {
  page->touching = false;
  touch_service_subscribe(touched, page);
}

void page_disappear(Page *page) {
  touch_service_unsubscribe();
}

static Layer *create_layer(Page *page, GRect frame, LayerUpdateProc draw) {
  Layer *layer = layer_create_with_data(frame, sizeof(Page *));
  *(Page **)layer_get_data(layer) = page;
  layer_set_update_proc(layer, draw);
  return layer;
}

Page *page_create(Window *window, const PageHandlers *handlers, void *context) {
  Page *page = malloc(sizeof(Page));
  *page = (Page) {
    .window = window,
    .handlers = handlers,
    .context = context,
    .heading = "",
    .body = "",
    .footer = "",
  };
  window_set_background_color(window, BACKGROUND_COLOR);
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  page->scroll = scroll_layer_create(bounds);
  scroll_layer_set_shadow_hidden(page->scroll, true);
  page->content = create_layer(page, bounds, draw_content);
  scroll_layer_add_child(page->scroll, page->content);
  layer_add_child(root, scroll_layer_get_layer(page->scroll));
  page->message = create_layer(page, bounds, draw_message);
  layer_add_child(root, page->message);
  show_layers(page, false);

  window_set_click_config_provider_with_context(window, click_config, page);
  // The system's touch bridge would press buttons for the gestures read here.
  window_set_touch_bridge_disabled(window, true);
  return page;
}

void page_destroy(Page *page) {
  layer_destroy(page->message);
  layer_destroy(page->content);
  scroll_layer_destroy(page->scroll);
  free(page);
}
