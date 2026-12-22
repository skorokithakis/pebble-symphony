#pragma once
#include <pebble.h>
#include "icons.h"
#include "protocol.h"

// A window with a paged list of rows, each a title above a line of details.

typedef struct List List;

typedef struct {
  // The messages that ask the phone for a page and that bring it back.
  MessageType request;
  MessageType answer;
  const char *loading_title;
  const char *error_title;
  const char *empty_title;
  const char *empty_message;
  const char *title_font;
  // The graphic for a row's line of details. May be NULL.
  Icon (*icon)(const char *meta);
  void (*selected)(List *list, const char *id);
} ListKind;

// The owner is the ticket the list belongs to, or "" for the list of tickets.
// The list frees itself when its window leaves the stack.
Window *list_create(const ListKind *kind, const char *owner);

const char *list_owner(const List *list);

// The title of the selected row, valid while the list is open.
const char *list_selected_title(const List *list);
