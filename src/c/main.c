#include <pebble.h>
#include "actions.h"
#include "list.h"
#include "protocol.h"
#include "reader.h"
#include "view.h"

static View *s_tickets;

static View *visible_view(void) {
  return window_get_user_data(window_stack_get_top_window());
}

static void open_ticket(List *tickets, const char *owner) {
  window_stack_push(reader_create(owner, NULL, actions_open), true);
}

static const ListKind s_tickets_kind = {
  .request = MessageRefresh,
  .answer = MessageTickets,
  .loading_title = "Loading tickets",
  .error_title = "Can't load tickets",
  .empty_title = "No tickets",
  .empty_message = "Nothing needs input, is in QA or is in progress.",
  .title_font = TITLE_FONT,
  .icon = icon_for_ticket,
  .selected = open_ticket,
};

static void show_tickets(void) {
  Window *tickets = list_create(&s_tickets_kind, "");
  s_tickets = window_get_user_data(tickets);
  window_stack_push(tickets, false);
}

static void message_received(MessageType type, char *payload, size_t length) {
  // Everything open belongs to the old server, so start again from a new list.
  if (type == MessageServerChanged) {
    actions_cancel_dictation();
    window_stack_pop_all(false);
    show_tickets();
    free(payload);
    return;
  }
  View *visible = visible_view();
  if (type == visible->answer) {
    visible->receive(visible, payload, length);
    return;
  }
  // The list of tickets is also brought up to date while another window covers it.
  if (type == MessageTickets) {
    s_tickets->receive(s_tickets, payload, length);
    return;
  }
  if (type == MessageNotConfigured) {
    view_set_state(visible, ViewNotConfigured);
  } else if (type == MessageError) {
    view_set_error(visible, payload);
  }
  free(payload);
}

static void connection_changed(bool connected) {
  View *visible = visible_view();
  view_set_state(visible, connected ? ViewLoading : ViewNoPhone);
  if (connected) {
    view_refresh(visible);
  }
}

int main(void) {
  // Keys that mark repeats of one reply must differ between launches.
  srand(time(NULL));
  protocol_init(message_received);
  app_touch_navigation_enable(true);
  connection_service_subscribe((ConnectionHandlers) {
    .pebble_app_connection_handler = connection_changed,
  });
  show_tickets();
  app_event_loop();
  actions_deinit();
  connection_service_unsubscribe();
  protocol_deinit();
}
