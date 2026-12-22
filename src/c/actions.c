#include "actions.h"
#include "list.h"
#include "page.h"
#include "protocol.h"
#include "questions.h"
#include "reader.h"
#include "view.h"

// The phone gives up on the server well before this.
#define SEND_TIMEOUT_MILLISECONDS 30000
#define KEY_SIZE 32
#define OWNER_SIZE 48
#define REPLY_SIZE 48

typedef struct {
  const char *id;
  const char *confirm_heading;
  const char *confirm_body;
  const char *confirm_footer;
  const char *failed_heading;
  // Done, parked and replied tickets leave the user nothing more to do with them.
  bool returns_to_list;
} Action;

static const Action s_reply = {
  .id = "reply",
  .confirm_heading = "Send this reply?",
  .confirm_footer = "Select to send.",
  .failed_heading = "Reply not sent",
  .returns_to_list = true,
};

static const Action s_done = {
  .id = "done",
  .failed_heading = "Not marked done",
  .returns_to_list = true,
};

static const Action s_park = {
  .id = "park",
  .failed_heading = "Not parked",
  .returns_to_list = true,
};

static const Action s_start_qa = {
  .id = "qa",
  .failed_heading = "QA not started",
};

static const Action s_stop = {
  .id = "stop",
  .confirm_heading = "Stop the agent?",
  .confirm_body = "This interrupts its work.",
  .confirm_footer = "Select to stop.",
  .failed_heading = "Not stopped",
};

// The window that confirms and sends one action. Its text is kept until the window closes.
typedef struct {
  View view;
  Window *window;
  Page *page;
  AppTimer *timer;
  const Action *action;
  // "ticket id|server stamp".
  char owner[OWNER_SIZE];
  // Sent again on a retry, so that the server stores a reply only once.
  char key[KEY_SIZE];
  // The reply whose questions the text answers, or "".
  char reply_id[REPLY_SIZE];
  char *text;
  // The error and the text, for the failure screen.
  char *failure;
  bool sending;
} Sender;

// What the page draws while sending. Not the window's own view, which errors about other
// requests can change.
static const View s_sending = {.state = ViewLoading};

// The reader that the menu was opened from, and the ticket the menu is about.
static Window *s_reader;
static char s_owner[OWNER_SIZE];
static DictationSession *s_dictation;
static Dictated s_dictated;
static void *s_dictated_context;

static void show_confirmation(Sender *sender) {
  const char *body = sender->action->confirm_body ? sender->action->confirm_body : sender->text;
  page_show_text(sender->page, sender->action->confirm_heading, IconNone, body,
                 sender->action->confirm_footer, PageTop);
}

static void show_failure(Sender *sender, const char *error) {
  sender->sending = false;
  if (sender->timer) {
    app_timer_cancel(sender->timer);
    sender->timer = NULL;
  }
  free(sender->failure);
  size_t size = strlen(error) + strlen(sender->text) + 3;
  sender->failure = malloc(size);
  snprintf(sender->failure, size, "%s%s%s", error, sender->text[0] ? "\n\n" : "", sender->text);
  page_show_text(sender->page, sender->action->failed_heading, IconError, sender->failure,
                 "Select to retry. Back discards.", PageTop);
  vibes_double_pulse();
}

static void send_timed_out(void *context) {
  Sender *sender = context;
  sender->timer = NULL;
  show_failure(sender, "The phone app did not answer.");
}

static void start_sending(Sender *sender) {
  if (!connection_service_peek_pebble_app_connection()) {
    show_failure(sender, "No phone connection.");
    return;
  }
  size_t size = strlen(sender->owner) + strlen(sender->key) + strlen(sender->reply_id) +
                strlen(sender->text) + 16;
  char *request = malloc(size);
  snprintf(request, size, "%s%c%s%c%s%c%s%c%s", sender->owner, FIELD_SEPARATOR, sender->key,
           FIELD_SEPARATOR, sender->action->id, FIELD_SEPARATOR, sender->reply_id,
           FIELD_SEPARATOR, sender->text);
  sender->sending = true;
  page_show_message(sender->page, &s_sending, "Sending", "");
  sender->timer = app_timer_register(SEND_TIMEOUT_MILLISECONDS, send_timed_out, sender);
  protocol_send(MessagePerform, request);
  free(request);
}

// Closes the windows above the given one.
static void close_down_to(Window *window) {
  while (window_stack_get_top_window() != window) {
    window_stack_pop(false);
  }
}

// The answer is the draft's key, then an error or nothing.
static void performed(View *view, char *payload, size_t length) {
  Sender *sender = (Sender *)view;
  char *cursor = payload;
  const char *key = protocol_next_field(&cursor, FIELD_SEPARATOR);
  if (strcmp(key, sender->key) != 0) {
    free(payload);
    return;
  }
  if (cursor[0]) {
    show_failure(sender, cursor);
    free(payload);
    return;
  }
  free(payload);
  vibes_short_pulse();
  bool to_list = sender->action->returns_to_list;
  close_down_to(s_reader);
  if (to_list) {
    // Only the list of tickets is below the reader.
    window_stack_pop(true);
  }
}

// A draft has nothing to refresh, and errors about other requests do not concern it.
static void ignore(View *view) {}

static void check_sender(View *view) {
  Sender *sender = (Sender *)view;
  // A check would take the place of a send that is still waiting its turn.
  if (!sender->sending) {
    protocol_send(MessageCheck, sender->owner);
  }
}

static void select_sender(void *context) {
  Sender *sender = context;
  if (!sender->sending) {
    start_sending(sender);
  }
}

// Leaving while a send is in progress would invite a second copy of the same thing.
static void leave_sender(void *context) {
  Sender *sender = context;
  if (!sender->sending) {
    window_stack_pop(true);
  }
}

static const PageHandlers s_sender_handlers = {
  .select = select_sender,
  .back = leave_sender,
};

static void sender_load(Window *window) {
  Sender *sender = window_get_user_data(window);
  sender->page = page_create(window, &s_sender_handlers, sender);
  if (sender->action->confirm_heading && !sender->sending) {
    show_confirmation(sender);
  } else {
    start_sending(sender);
  }
}

static void sender_appear(Window *window) {
  Sender *sender = window_get_user_data(window);
  page_appear(sender->page);
  view_appear(window);
}

static void sender_disappear(Window *window) {
  Sender *sender = window_get_user_data(window);
  page_disappear(sender->page);
  view_disappear(window);
}

static void sender_unload(Window *window) {
  Sender *sender = window_get_user_data(window);
  if (sender->timer) {
    app_timer_cancel(sender->timer);
  }
  page_destroy(sender->page);
  window_destroy(window);
  free(sender->text);
  free(sender->failure);
  free(sender);
}

// Dictated text is sent at once, because the dictation screen has already confirmed it.
static void open_sender(const Action *action, const char *reply_id, const char *text,
                        bool send_at_once) {
  Sender *sender = malloc(sizeof(Sender));
  *sender = (Sender) {
    .view = {.state = ViewContent, .answer = MessagePerformed, .receive = performed,
             .update = ignore, .request = check_sender},
    .window = window_create(),
    .action = action,
    .text = malloc(strlen(text) + 1),
    .sending = send_at_once,
  };
  strcpy(sender->text, text);
  snprintf(sender->reply_id, sizeof(sender->reply_id), "%s", reply_id);
  snprintf(sender->owner, sizeof(sender->owner), "%s", s_owner);
  snprintf(sender->key, sizeof(sender->key), "pebble-%lx-%x", (long)time(NULL), rand());
  window_set_user_data(sender->window, sender);
  window_set_window_handlers(sender->window, (WindowHandlers) {
    .load = sender_load,
    .appear = sender_appear,
    .disappear = sender_disappear,
    .unload = sender_unload,
  });
  window_stack_push(sender->window, true);
}

void actions_send_answers(const char *reply_id, const char *text) {
  // The review screen was the confirmation.
  open_sender(&s_reply, reply_id, text, true);
}

static void dictation_finished(DictationSession *session, DictationSessionStatus status,
                               char *transcription, void *context) {
  // The dictation screen explains its own failures.
  if (status == DictationSessionStatusSuccess) {
    s_dictated(transcription, s_dictated_context);
  }
}

void actions_dictate(Dictated dictated, void *context) {
  if (!s_dictation) {
    // Size 0 lets the transcription be as long as it needs.
    s_dictation = dictation_session_create(0, dictation_finished, NULL);
  }
  if (s_dictation) {
    s_dictated = dictated;
    s_dictated_context = context;
    dictation_session_start(s_dictation);
  }
}

void actions_cancel_dictation(void) {
  if (s_dictation) {
    dictation_session_stop(s_dictation);
  }
}

static void reply_dictated(const char *text, void *context) {
  open_sender(&s_reply, "", text, true);
}

static void open_comment(List *history, const char *comment_id) {
  window_stack_push(reader_create(list_owner(history), comment_id, NULL), true);
}

static const ListKind s_history_kind = {
  .request = MessageListHistory,
  .answer = MessageHistory,
  .loading_title = "Loading comments",
  .error_title = "Can't load comments",
  .empty_title = "No comments",
  .empty_message = "",
  .title_font = BODY_FONT,
  .icon = icon_for_comment,
  .selected = open_comment,
};

static void send_canned(List *list, const char *id);

static const ListKind s_canned_kind = {
  .request = MessageListCanned,
  .answer = MessageCanned,
  .loading_title = "Loading replies",
  .error_title = "Can't load replies",
  .empty_title = "No replies",
  .empty_message = "Add canned replies in Symphony's settings.",
  .title_font = TITLE_FONT,
  .selected = send_canned,
};

static void send_canned(List *list, const char *id) {
  open_sender(&s_reply, "", list_selected_title(list), false);
}

static void chosen(List *menu, const char *id) {
  if (strcmp(id, "answer") == 0) {
    questions_open(s_owner);
  } else if (strcmp(id, "voice") == 0) {
    actions_dictate(reply_dictated, NULL);
  } else if (strcmp(id, "canned") == 0) {
    window_stack_push(list_create(&s_canned_kind, s_owner), true);
  } else if (strcmp(id, "history") == 0) {
    window_stack_push(list_create(&s_history_kind, s_owner), true);
  } else if (strcmp(id, s_done.id) == 0) {
    open_sender(&s_done, "", "", true);
  } else if (strcmp(id, s_park.id) == 0) {
    open_sender(&s_park, "", "", true);
  } else if (strcmp(id, s_start_qa.id) == 0) {
    open_sender(&s_start_qa, "", "", true);
  } else if (strcmp(id, s_stop.id) == 0) {
    open_sender(&s_stop, "", "", false);
  }
}

static const ListKind s_menu_kind = {
  .request = MessageListMenu,
  .answer = MessageMenu,
  .loading_title = "Loading actions",
  .error_title = "Can't load actions",
  .empty_title = "No actions",
  .empty_message = "",
  .title_font = TITLE_FONT,
  .selected = chosen,
};

void actions_open(const char *owner) {
  s_reader = window_stack_get_top_window();
  snprintf(s_owner, sizeof(s_owner), "%s", owner);
  window_stack_push(list_create(&s_menu_kind, s_owner), true);
}

void actions_deinit(void) {
  if (s_dictation) {
    dictation_session_destroy(s_dictation);
  }
}
