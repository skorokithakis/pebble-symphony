#include "list.h"
#include "view.h"

#define ID_SIZE 48
#define STAMP_SIZE 12
#define REQUEST_SIZE (2 * ID_SIZE + 16)
// Lines near the ends of a round screen keep this far from its edge, and are left out when
// that leaves too little to read.
#define EDGE_MARGIN 4
#define MINIMUM_LINE_WIDTH 90
// Letters such as "p" reach this far below their line.
#define DESCENDER_HEIGHT 4

typedef struct {
  const char *id;
  const char *title;
  const char *meta;
  bool unread;
} Row;

struct List {
  View view;
  const ListKind *kind;
  char owner[ID_SIZE];
  // The server that the list of tickets came from; empty until it arrives, and for other lists.
  char stamp[STAMP_SIZE];
  Window *window;
  MenuLayer *menu;
  // The rows point into this payload, so both are replaced together.
  char *payload;
  char *received_copy;
  size_t payload_length;
  Row *rows;
  uint16_t row_count;
  // Long lists arrive one page at a time.
  uint16_t page;
  uint16_t page_count;
  char selected_id[ID_SIZE];
  char position[24];
};

static bool showing_rows(const List *list) {
  return list->view.state == ViewContent && list->row_count > 0;
}

static uint16_t previous_rows(const List *list) {
  return list->page > 0 ? 1 : 0;
}

static uint16_t next_rows(const List *list) {
  return list->page + 1 < list->page_count ? 1 : 0;
}

// The rows that lead to other pages have no id, and are otherwise laid out like the rest.
static Row row_at(List *list, uint16_t index) {
  uint16_t first = previous_rows(list);
  if (index >= first && index - first < list->row_count) {
    return list->rows[index - first];
  }
  snprintf(list->position, sizeof(list->position), "Page %u of %u", list->page + 1,
           list->page_count);
  return (Row) {
    .id = "",
    .title = index < first ? "Previous page" : "Next page",
    .meta = list->position,
  };
}

// Only valid while the menu still shows the current rows.
static void remember_selection(List *list) {
  if (list->menu && showing_rows(list)) {
    Row row = row_at(list, menu_layer_get_selected_index(list->menu).row);
    if (row.id[0]) {
      snprintf(list->selected_id, sizeof(list->selected_id), "%s", row.id);
    }
  }
}

static void reload(List *list) {
  bool rows = showing_rows(list);
  // A message screen is a single full-height row, so that Select and tap work on it too.
  menu_layer_set_highlight_colors(list->menu, rows ? SELECTION_COLOR : BACKGROUND_COLOR,
                                  rows ? SELECTION_TEXT_COLOR : TEXT_COLOR);
  menu_layer_reload_data(list->menu);

  uint16_t selected = 0;
  if (rows) {
    selected = previous_rows(list);
    for (uint16_t index = 0; index < list->row_count; index++) {
      if (strcmp(list->rows[index].id, list->selected_id) == 0) {
        selected = previous_rows(list) + index;
      }
    }
  }
  menu_layer_set_selected_index(list->menu, MenuIndex(0, selected),
                                rows ? MenuRowAlignCenter : MenuRowAlignTop, false);
}

static void update(View *view) {
  List *list = (List *)view;
  if (list->menu) {
    reload(list);
  }
}

static void request(View *view) {
  List *list = (List *)view;
  remember_selection(list);
  char text[REQUEST_SIZE];
  if (list->owner[0]) {
    snprintf(text, sizeof(text), "%s%c%u%c%s", list->owner, FIELD_SEPARATOR, list->page,
             FIELD_SEPARATOR, list->selected_id);
  } else {
    snprintf(text, sizeof(text), "%u%c%s%c%s", list->page, FIELD_SEPARATOR, list->selected_id,
             FIELD_SEPARATOR, list->stamp);
  }
  protocol_send(list->kind->request, text);
}

static void receive(View *view, char *payload, size_t length) {
  List *list = (List *)view;
  // An unchanged list must not move the scroll position.
  if (list->view.state == ViewContent && list->received_copy && length == list->payload_length &&
      memcmp(payload, list->received_copy, length) == 0) {
    free(payload);
    return;
  }

  // The first record is the page position; the rest are rows.
  uint16_t records = 0;
  for (size_t index = 0; index < length; index++) {
    if (payload[index] == RECORD_SEPARATOR) {
      records++;
    }
  }
  if (!records) {
    free(payload);
    return;
  }
  uint16_t count = records - 1;
  Row *rows = count ? malloc(count * sizeof(Row)) : NULL;
  char *copy = malloc(length + 1);
  if ((count && !rows) || !copy) {
    free(rows);
    free(copy);
    free(payload);
    return;
  }
  memcpy(copy, payload, length + 1);

  char *cursor = payload;
  char *position = protocol_next_field(&cursor, RECORD_SEPARATOR);
  uint16_t page = atoi(protocol_next_field(&position, FIELD_SEPARATOR));
  uint16_t page_count = atoi(protocol_next_field(&position, FIELD_SEPARATOR));
  const char *owner = protocol_next_field(&position, FIELD_SEPARATOR);
  // A late answer for another ticket.
  if (strcmp(owner, list->owner) != 0) {
    free(rows);
    free(copy);
    free(payload);
    return;
  }
  for (uint16_t index = 0; index < count; index++) {
    char *record = protocol_next_field(&cursor, RECORD_SEPARATOR);
    rows[index].id = protocol_next_field(&record, FIELD_SEPARATOR);
    rows[index].unread = protocol_next_field(&record, FIELD_SEPARATOR)[0] == '1';
    rows[index].title = protocol_next_field(&record, FIELD_SEPARATOR);
    rows[index].meta = record;
  }

  remember_selection(list);
  snprintf(list->stamp, sizeof(list->stamp), "%s", position);
  free(list->payload);
  free(list->received_copy);
  free(list->rows);
  list->payload = payload;
  list->received_copy = copy;
  list->payload_length = length;
  list->rows = rows;
  list->row_count = count;
  list->page = page;
  list->page_count = page_count;
  view_set_state(&list->view, ViewContent);
}

// Unselected rows sit towards the top and bottom of a round display, where it is narrower.
static int16_t side_inset(MenuLayer *menu, MenuIndex *index) {
  return PBL_IF_ROUND_ELSE(menu_layer_is_index_selected(menu, index) ? 24 : 36, 6);
}

static GRect title_box(MenuLayer *menu, MenuIndex *index, int16_t width) {
  int16_t inset = side_inset(menu, index);
  uint16_t lines = PBL_IF_ROUND_ELSE(menu_layer_is_index_selected(menu, index) ? 2 : 1, 2);
  return GRect(inset, 0, width - 2 * inset, lines * TITLE_LINE_HEIGHT);
}

static int16_t title_height(List *list, MenuIndex *index, int16_t width) {
  GRect box = title_box(list->menu, index, width);
  return graphics_text_layout_get_content_size(
      row_at(list, index->row).title, fonts_get_system_font(list->kind->title_font), box,
      GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft).h;
}

static uint16_t get_number_of_rows(MenuLayer *menu, uint16_t section, void *context) {
  List *list = context;
  return showing_rows(list) ? previous_rows(list) + list->row_count + next_rows(list) : 1;
}

static int16_t get_cell_height(MenuLayer *menu, MenuIndex *index, void *context) {
  List *list = context;
  GRect bounds = layer_get_bounds(menu_layer_get_layer(menu));
  if (!showing_rows(list)) {
    return bounds.size.h;
  }
  int16_t meta_height = row_at(list, index->row).meta[0] ? META_HEIGHT : ROW_PADDING;
  return title_height(list, index, bounds.size.w) + meta_height + ROW_PADDING;
}

// Narrows a line of a row to what the screen shows of it, so that no letter is cut by the
// round edge. The selected row is in the middle, where it always fits.
static bool fit_line(const Layer *cell, GRect *line) {
  if (!PBL_IF_ROUND_ELSE(true, false) || menu_cell_layer_is_highlighted(cell)) {
    return true;
  }
  // The screen is a circle as wide as the row.
  int radius = layer_get_bounds(cell).size.w / 2;
  int top = layer_convert_point_to_screen(cell, line->origin).y;
  int above = abs(top - radius);
  int below = abs(top + line->size.h + DESCENDER_HEIGHT - radius);
  int distance = above > below ? above : below;
  int half = 0;
  while ((half + 1) * (half + 1) + distance * distance <= radius * radius) {
    half++;
  }
  int left = radius - half + EDGE_MARGIN;
  if (line->origin.x < left) {
    line->size.w -= 2 * (left - line->origin.x);
    line->origin.x = left;
  }
  return line->size.w >= MINIMUM_LINE_WIDTH;
}

static void draw_row(GContext *context, const Layer *cell, MenuIndex *index, void *data) {
  List *list = data;
  GRect bounds = layer_get_bounds(cell);
  if (!showing_rows(list)) {
    view_draw_message(context, bounds, &list->view, list->kind->loading_title,
                      list->kind->error_title, list->kind->empty_title,
                      list->kind->empty_message);
    return;
  }

  Row row = row_at(list, index->row);
  GTextAlignment alignment = PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft);
  int16_t height = title_height(list, index, bounds.size.w);
  GRect box = title_box(list->menu, index, bounds.size.w);
  box.size.h = height;
  // Details without their title say nothing, so the whole row is left out.
  if (!fit_line(cell, &box)) {
    return;
  }
  graphics_draw_text(context, row.title, fonts_get_system_font(list->kind->title_font), box,
                     GTextOverflowModeTrailingEllipsis, alignment, NULL);

  int16_t inset = side_inset(list->menu, index);
  GRect meta_box = GRect(inset, height, bounds.size.w - 2 * inset, META_HEIGHT);
  Icon icon = list->kind->icon ? list->kind->icon(row.meta) : IconNone;
  if (fit_line(cell, &meta_box)) {
    label_lay_out(context, row.meta, icon, row.unread, meta_box, alignment,
                  menu_cell_layer_is_highlighted(cell) ? SELECTION_TEXT_COLOR : TEXT_COLOR);
  }
}

static void select_click(MenuLayer *menu, MenuIndex *index, void *context) {
  List *list = context;
  if (!showing_rows(list)) {
    if (list->view.state != ViewLoading) {
      view_retry(&list->view);
    }
    return;
  }
  Row row = row_at(list, index->row);
  if (row.id[0]) {
    list->kind->selected(list, row.id);
    return;
  }
  uint16_t page = index->row < previous_rows(list) ? list->page - 1 : list->page + 1;
  view_set_state(&list->view, ViewLoading);
  list->page = page;
  list->selected_id[0] = '\0';
  view_refresh(&list->view);
}

static void window_load(Window *window) {
  List *list = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  window_set_background_color(window, BACKGROUND_COLOR);
  list->menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_normal_colors(list->menu, BACKGROUND_COLOR, TEXT_COLOR);
  menu_layer_set_callbacks(list->menu, list, (MenuLayerCallbacks) {
    .get_num_rows = get_number_of_rows,
    .get_cell_height = get_cell_height,
    .draw_row = draw_row,
    .select_click = select_click,
  });
  menu_layer_set_click_config_onto_window(list->menu, window);
  layer_add_child(root, menu_layer_get_layer(list->menu));
  reload(list);
}

static void window_unload(Window *window) {
  List *list = window_get_user_data(window);
  menu_layer_destroy(list->menu);
  window_destroy(window);
  free(list->payload);
  free(list->received_copy);
  free(list->rows);
  free(list);
}

Window *list_create(const ListKind *kind, const char *owner) {
  List *list = malloc(sizeof(List));
  *list = (List) {
    .view = {
        .state = ViewLoading,
        .answer = kind->answer,
        .receive = receive,
        .update = update,
        .request = request,
    },
    .kind = kind,
    .window = window_create(),
    .page_count = 1,
  };
  snprintf(list->owner, sizeof(list->owner), "%s", owner);
  window_set_user_data(list->window, list);
  window_set_window_handlers(list->window, (WindowHandlers) {
    .load = window_load,
    .appear = view_appear,
    .disappear = view_disappear,
    .unload = window_unload,
  });
  return list->window;
}

const char *list_owner(const List *list) {
  return list->owner;
}

const char *list_selected_title(const List *list) {
  uint16_t row = menu_layer_get_selected_index(list->menu).row;
  return list->rows[row - previous_rows(list)].title;
}
