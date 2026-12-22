#include "reader.h"
#include "page.h"
#include "protocol.h"
#include "view.h"

#define ID_SIZE 48
#define REQUEST_SIZE (3 * ID_SIZE + 16)
#define FOOTER_SIZE 48

typedef struct Reader Reader;

struct Reader {
  View view;
  Window *window;
  Page *page;
  void (*open_actions)(const char *owner);
  char owner[ID_SIZE];
  // Empty to follow the latest reply.
  char wanted_key[ID_SIZE];
  char shown_key[ID_SIZE];
  uint16_t section;
  uint16_t section_count;
  uint16_t shown_section;
  bool has_shown;
  // The heading and body point into this payload.
  char *payload;
  char *received_copy;
  size_t payload_length;
  const char *heading;
  const char *body;
  char footer[FOOTER_SIZE];
};

static void request(View *view) {
  Reader *reader = (Reader *)view;
  char text[REQUEST_SIZE];
  snprintf(text, sizeof(text), "%s%c%s%c%u%c%s", reader->owner, FIELD_SEPARATOR,
           reader->wanted_key, FIELD_SEPARATOR, reader->section, FIELD_SEPARATOR,
           reader->shown_key);
  protocol_send(MessageReadComment, text);
}

static void change_section(void *context, int direction) {
  Reader *reader = context;
  int section = reader->shown_section + direction;
  if (section >= 0 && section < reader->section_count) {
    reader->section = section;
    view_refresh(&reader->view);
  }
}

static void show_text(Reader *reader, PagePosition position) {
  page_show_text(reader->page, reader->heading, icon_for_comment(reader->heading), reader->body,
                 reader->footer, position);
}

static void update(View *view) {
  Reader *reader = (Reader *)view;
  if (!reader->page) {
    return;
  }
  if (view->state == ViewContent) {
    show_text(reader, PageSamePosition);
  } else {
    page_show_message(reader->page, view, "Loading comment", "Can't load comment");
  }
}

static void receive(View *view, char *payload, size_t length) {
  Reader *reader = (Reader *)view;
  // An unchanged comment must not move the scroll position.
  if (reader->view.state == ViewContent && reader->received_copy &&
      length == reader->payload_length &&
      memcmp(payload, reader->received_copy, length) == 0) {
    free(payload);
    return;
  }
  char *copy = malloc(length + 1);
  if (!copy) {
    free(payload);
    return;
  }
  memcpy(copy, payload, length + 1);

  char *cursor = payload;
  char *header = protocol_next_field(&cursor, RECORD_SEPARATOR);
  const char *owner = protocol_next_field(&header, FIELD_SEPARATOR);
  const char *wanted_key = protocol_next_field(&header, FIELD_SEPARATOR);
  // A late answer for another screen.
  if (strcmp(owner, reader->owner) != 0 || strcmp(wanted_key, reader->wanted_key) != 0) {
    free(copy);
    free(payload);
    return;
  }
  const char *key = protocol_next_field(&header, FIELD_SEPARATOR);
  uint16_t section = atoi(protocol_next_field(&header, FIELD_SEPARATOR));
  uint16_t section_count = atoi(protocol_next_field(&header, FIELD_SEPARATOR));

  bool same_comment = reader->has_shown && strcmp(key, reader->shown_key) == 0;
  bool same_section = same_comment && section == reader->shown_section;
  // Going back a section continues from its end.
  bool from_end = same_comment && section < reader->shown_section;

  snprintf(reader->shown_key, sizeof(reader->shown_key), "%s", key);
  reader->section = section;
  reader->shown_section = section;
  reader->section_count = section_count;
  // Only now is the reply that the ticket opened at in front of the user.
  if (!reader->has_shown && !reader->wanted_key[0] && key[0]) {
    char seen[REQUEST_SIZE];
    snprintf(seen, sizeof(seen), "%s%c%s", reader->owner, FIELD_SEPARATOR, key);
    protocol_send(MessageSeen, seen);
  }
  reader->has_shown = true;
  free(reader->payload);
  free(reader->received_copy);
  reader->payload = payload;
  reader->received_copy = copy;
  reader->payload_length = length;
  reader->heading = header;
  reader->body = cursor;
  if (section + 1 < section_count) {
    snprintf(reader->footer, sizeof(reader->footer), "Part %u of %u. Scroll for more.",
             section + 1, section_count);
  } else if (!reader->wanted_key[0]) {
    snprintf(reader->footer, sizeof(reader->footer), "Select for actions.");
  } else {
    reader->footer[0] = '\0';
  }

  reader->view.state = ViewContent;
  show_text(reader, same_section ? PageSamePosition : from_end ? PageEnd : PageTop);
}

static void select_reader(void *context) {
  Reader *reader = context;
  if (reader->view.state != ViewContent) {
    if (reader->view.state != ViewLoading) {
      view_retry(&reader->view);
    }
  } else if (!reader->wanted_key[0]) {
    reader->open_actions(reader->owner);
  }
}

static const PageHandlers s_page_handlers = {
  .select = select_reader,
  .past_end = change_section,
};

static void window_appear(Window *window) {
  Reader *reader = window_get_user_data(window);
  page_appear(reader->page);
  view_appear(window);
}

static void window_disappear(Window *window) {
  Reader *reader = window_get_user_data(window);
  page_disappear(reader->page);
  view_disappear(window);
}

static void window_load(Window *window) {
  Reader *reader = window_get_user_data(window);
  reader->page = page_create(window, &s_page_handlers, reader);
  update(&reader->view);
}

static void window_unload(Window *window) {
  Reader *reader = window_get_user_data(window);
  page_destroy(reader->page);
  window_destroy(window);
  free(reader->payload);
  free(reader->received_copy);
  free(reader);
}

Window *reader_create(const char *owner, const char *comment_id,
                      void (*open_actions)(const char *owner)) {
  Reader *reader = malloc(sizeof(Reader));
  *reader = (Reader) {
    .view = {
        .state = ViewLoading,
        .answer = MessageComment,
        .receive = receive,
        .update = update,
        .request = request,
    },
    .window = window_create(),
    .open_actions = open_actions,
  };
  snprintf(reader->owner, sizeof(reader->owner), "%s", owner);
  snprintf(reader->wanted_key, sizeof(reader->wanted_key), "%s", comment_id ? comment_id : "");
  window_set_user_data(reader->window, reader);
  window_set_window_handlers(reader->window, (WindowHandlers) {
    .load = window_load,
    .appear = window_appear,
    .disappear = window_disappear,
    .unload = window_unload,
  });
  return reader->window;
}
