#include "questions.h"
#include "actions.h"
#include "page.h"
#include "protocol.h"
#include "view.h"

#define OWNER_SIZE 48
#define REPLY_SIZE 48
#define HEADING_SIZE 32
// The options, and after them "Next", "Answer by voice" and "Skip".
#define MAXIMUM_OPTIONS (PAGE_MAXIMUM_CHOICES - 3)

typedef enum {
  ChooseOne,
  ChooseMany,
  FreeText,
} Kind;

typedef struct {
  Kind kind;
  const char *text;
  const char *options[MAXIMUM_OPTIONS];
  uint16_t option_count;
  // The answer: chosen options, or dictated text, or neither when skipped.
  uint32_t chosen;
  char *voice;
} Question;

// Numbers each version of the answers, so that a review is only accepted for the one it was
// written from.
static uint32_t s_draft;

typedef struct {
  View view;
  Window *window;
  Page *page;
  char owner[OWNER_SIZE];
  char reply_id[REPLY_SIZE];
  // The questions point into this.
  char *cards;
  Question *questions;
  uint16_t count;
  // The question on screen; the count itself is the review.
  uint16_t index;
  char *note;
  // What would be sent, as the phone wrote it. NULL until it arrives.
  char *review;
  char *review_body;
  char heading[HEADING_SIZE];
  // The text of the choices and of the question with its dictated answer.
  char *labels[PAGE_MAXIMUM_CHOICES];
  const char *choices[PAGE_MAXIMUM_CHOICES];
  uint16_t choice_count;
  char *body;
} Flow;

static char *joined(const char *first, const char *second) {
  size_t size = strlen(first) + strlen(second) + 1;
  char *text = malloc(size);
  snprintf(text, size, "%s%s", first, second);
  return text;
}

static void add_choice(Flow *flow, const char *mark, const char *text) {
  flow->labels[flow->choice_count] = joined(mark, text);
  flow->choices[flow->choice_count] = flow->labels[flow->choice_count];
  flow->choice_count++;
}

static void clear_choices(Flow *flow) {
  for (int index = 0; index < flow->choice_count; index++) {
    free(flow->labels[index]);
  }
  flow->choice_count = 0;
  free(flow->body);
  flow->body = NULL;
}

// Whether the screen still needs something from the phone.
static bool waiting(const Flow *flow) {
  return !flow->cards || (flow->index == flow->count && !flow->review);
}

static void show(Flow *flow, uint16_t selected, PagePosition position) {
  if (waiting(flow)) {
    page_show_message(flow->page, &flow->view, "Loading questions", "Can't continue");
    return;
  }
  clear_choices(flow);
  const char *body;
  if (flow->index == flow->count) {
    snprintf(flow->heading, sizeof(flow->heading), "Your answers");
    body = flow->review_body[0] ? flow->review_body : "Nothing to send.";
    if (flow->review_body[0]) {
      add_choice(flow, "", "Send");
    }
    add_choice(flow, "", flow->note ? "Replace note" : "Add a note");
  } else {
    Question *question = &flow->questions[flow->index];
    snprintf(flow->heading, sizeof(flow->heading), "Question %u of %u", flow->index + 1,
             flow->count);
    body = question->text;
    if (question->voice) {
      char *answered = joined(question->text, "\n\nYour answer: ");
      flow->body = joined(answered, question->voice);
      free(answered);
      body = flow->body;
    }
    for (int option = 0; option < question->option_count; option++) {
      bool chosen = question->chosen & (1u << option);
      const char *mark = question->kind == ChooseMany ? (chosen ? "[x] " : "[ ] ")
                                                      : (chosen ? "[x] " : "");
      add_choice(flow, mark, question->options[option]);
    }
    if (question->kind == ChooseMany) {
      add_choice(flow, "", "Next");
    }
    add_choice(flow, "", "Answer by voice");
    add_choice(flow, "", "Skip");
  }
  page_show_choices(flow->page, flow->heading, body, flow->choices, flow->choice_count,
                    selected < flow->choice_count ? selected : 0, position);
}

static void forget_review(Flow *flow) {
  free(flow->review);
  flow->review = NULL;
  s_draft++;
}

// Moves to a question or to the review, which the phone has to write.
static void go_to(Flow *flow, uint16_t index) {
  flow->index = index;
  forget_review(flow);
  if (waiting(flow)) {
    flow->view.state = ViewLoading;
  }
  show(flow, 0, PageTop);
  if (waiting(flow)) {
    view_refresh(&flow->view);
  }
}

static void request(View *view) {
  Flow *flow = (Flow *)view;
  if (!flow->cards) {
    flow->view.answer = MessageCards;
    protocol_send(MessageListCards, flow->owner);
    return;
  }
  if (!waiting(flow)) {
    protocol_send(MessageCheck, flow->owner);
    return;
  }
  flow->view.answer = MessageReview;
  size_t size = strlen(flow->owner) + strlen(flow->reply_id) + 20 +
                (flow->note ? strlen(flow->note) : 0);
  for (int index = 0; index < flow->count; index++) {
    size += 2 + 3 * MAXIMUM_OPTIONS +
            (flow->questions[index].voice ? strlen(flow->questions[index].voice) : 0);
  }
  char *text = malloc(size);
  size_t used = snprintf(text, size, "%s%c%lu%c%s%c%s", flow->owner, FIELD_SEPARATOR,
                         (unsigned long)s_draft, FIELD_SEPARATOR, flow->reply_id,
                         FIELD_SEPARATOR, flow->note ? flow->note : "");
  // One field for each question: "t" and dictated text, or "o" and the chosen options.
  for (int index = 0; index < flow->count; index++) {
    Question *question = &flow->questions[index];
    if (question->voice) {
      used += snprintf(text + used, size - used, "%ct%s", FIELD_SEPARATOR, question->voice);
      continue;
    }
    used += snprintf(text + used, size - used, "%co", FIELD_SEPARATOR);
    for (int option = 0; option < question->option_count; option++) {
      if (question->chosen & (1u << option)) {
        used += snprintf(text + used, size - used, "%d,", option);
      }
    }
  }
  protocol_send(MessageCompose, text);
  free(text);
}

// The first record names the owner and the reply; then there is one for each question:
// its kind, its text and its options.
static bool read_cards(Flow *flow, char *payload, size_t length) {
  uint16_t records = 0;
  for (size_t index = 0; index < length; index++) {
    if (payload[index] == RECORD_SEPARATOR) {
      records++;
    }
  }
  char *cursor = payload;
  char *header = protocol_next_field(&cursor, RECORD_SEPARATOR);
  const char *owner = protocol_next_field(&header, FIELD_SEPARATOR);
  if (records < 2 || strcmp(owner, flow->owner) != 0) {
    return false;
  }
  snprintf(flow->reply_id, sizeof(flow->reply_id), "%s", header);
  flow->count = records - 1;
  flow->questions = calloc(flow->count, sizeof(Question));
  for (int index = 0; index < flow->count; index++) {
    Question *question = &flow->questions[index];
    char *record = protocol_next_field(&cursor, RECORD_SEPARATOR);
    const char *kind = protocol_next_field(&record, FIELD_SEPARATOR);
    question->kind = kind[0] == 'm' ? ChooseMany : kind[0] == 'f' ? FreeText : ChooseOne;
    question->text = protocol_next_field(&record, FIELD_SEPARATOR);
    while (record[0] && question->option_count < MAXIMUM_OPTIONS) {
      question->options[question->option_count++] =
          protocol_next_field(&record, FIELD_SEPARATOR);
    }
  }
  return true;
}

static void receive(View *view, char *payload, size_t length) {
  Flow *flow = (Flow *)view;
  if (!flow->cards) {
    if (!read_cards(flow, payload, length)) {
      free(payload);
      return;
    }
    flow->cards = payload;
  } else {
    char *cursor = payload;
    char *header = protocol_next_field(&cursor, RECORD_SEPARATOR);
    const char *owner = protocol_next_field(&header, FIELD_SEPARATOR);
    protocol_next_field(&header, FIELD_SEPARATOR);
    // Only the review of the answers as they are now.
    if (flow->index != flow->count || flow->review || strcmp(owner, flow->owner) != 0 ||
        strtoul(header, NULL, 10) != s_draft) {
      free(payload);
      return;
    }
    flow->review = payload;
    flow->review_body = cursor;
  }
  flow->view.state = ViewContent;
  show(flow, 0, PageTop);
}

static void update(View *view) {
  Flow *flow = (Flow *)view;
  // Answers are kept on screen through connection changes and errors about other requests.
  if (flow->page && waiting(flow)) {
    show(flow, 0, PageTop);
  }
}

static void answer_dictated(const char *text, void *context) {
  Flow *flow = context;
  if (flow->index == flow->count) {
    free(flow->note);
    flow->note = joined("", text);
    go_to(flow, flow->count);
    return;
  }
  Question *question = &flow->questions[flow->index];
  free(question->voice);
  question->voice = joined("", text);
  question->chosen = 0;
  go_to(flow, flow->index + 1);
}

static void select_flow(void *context) {
  Flow *flow = context;
  if (waiting(flow)) {
    if (flow->view.state != ViewLoading) {
      view_retry(&flow->view);
    }
    return;
  }
  uint16_t selected = page_selected_choice(flow->page);
  if (flow->index == flow->count) {
    if (flow->review_body[0] && selected == 0) {
      actions_send_answers(flow->reply_id, flow->review_body);
    } else {
      actions_dictate(answer_dictated, flow);
    }
    return;
  }
  Question *question = &flow->questions[flow->index];
  if (selected < question->option_count) {
    free(question->voice);
    question->voice = NULL;
    if (question->kind == ChooseMany) {
      question->chosen ^= 1u << selected;
      show(flow, selected, PageSamePosition);
    } else {
      question->chosen = 1u << selected;
      go_to(flow, flow->index + 1);
    }
    return;
  }
  // The rows after the options.
  uint16_t extra = selected - question->option_count;
  if (question->kind == ChooseMany) {
    if (extra == 0) {
      go_to(flow, flow->index + 1);
      return;
    }
    extra--;
  }
  if (extra == 0) {
    actions_dictate(answer_dictated, flow);
  } else {
    question->chosen = 0;
    free(question->voice);
    question->voice = NULL;
    go_to(flow, flow->index + 1);
  }
}

static void back(void *context) {
  Flow *flow = context;
  if (flow->cards && flow->index > 0) {
    go_to(flow, flow->index - 1);
  } else {
    window_stack_pop(true);
  }
}

static const PageHandlers s_page_handlers = {
  .select = select_flow,
  .back = back,
};

static void window_load(Window *window) {
  Flow *flow = window_get_user_data(window);
  flow->page = page_create(window, &s_page_handlers, flow);
  show(flow, 0, PageTop);
}

static void window_appear(Window *window) {
  Flow *flow = window_get_user_data(window);
  page_appear(flow->page);
  view_appear(window);
}

static void window_disappear(Window *window) {
  Flow *flow = window_get_user_data(window);
  page_disappear(flow->page);
  view_disappear(window);
}

static void window_unload(Window *window) {
  Flow *flow = window_get_user_data(window);
  page_destroy(flow->page);
  window_destroy(window);
  clear_choices(flow);
  for (int index = 0; index < flow->count; index++) {
    free(flow->questions[index].voice);
  }
  free(flow->questions);
  free(flow->cards);
  free(flow->note);
  free(flow->review);
  free(flow);
}

void questions_open(const char *owner) {
  Flow *flow = malloc(sizeof(Flow));
  *flow = (Flow) {
    .view = {
        .state = ViewLoading,
        .answer = MessageCards,
        .receive = receive,
        .update = update,
        .request = request,
    },
    .window = window_create(),
  };
  snprintf(flow->owner, sizeof(flow->owner), "%s", owner);
  window_set_user_data(flow->window, flow);
  window_set_window_handlers(flow->window, (WindowHandlers) {
    .load = window_load,
    .appear = window_appear,
    .disappear = window_disappear,
    .unload = window_unload,
  });
  window_stack_push(flow->window, true);
}
